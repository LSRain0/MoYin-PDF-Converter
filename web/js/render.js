// 预览与导出渲染。拼进页面后与 host.js / app.js 共享作用域。

function mapRelativeImageSources(container) {
  if (!state.assetsMapped) {
    return;
  }

  const revision = state.assetRevision
    ? `revision=${encodeURIComponent(state.assetRevision)}&`
    : "";
  const assetUrl = `https://md-assets.local/image?${revision}path=`;
  for (const image of container.querySelectorAll("img[src]")) {
    const source = image.getAttribute("src") || "";
    const legacyAsset = /^https:\/\/md-assets\.local\/image\?path=(.*)$/i.exec(source);
    if (legacyAsset && revision) {
      image.setAttribute("src", assetUrl + legacyAsset[1]);
      continue;
    }
    if (!source ||
        /^(?:data:|blob:|https?:|\/\/|#)/i.test(source)) {
      continue;
    }

    const isWindowsPath = /^(?:[a-z]:[\\/]|\\\\)/i.test(source);
    const isFileUrl = /^file:/i.test(source);
    const hasOtherScheme = /^[a-z][a-z0-9+.-]*:/i.test(source);
    if (hasOtherScheme && !isWindowsPath && !isFileUrl) {
      continue;
    }

    image.setAttribute("src", assetUrl + encodeURIComponent(source));
  }
}

function hasUnmappedRelativeImage(markdown) {
  if (state.assetsMapped) {
    return false;
  }
  const pattern = /!\[[^\]]*]\(\s*<?([^)\s>]+)>?/g;
  let match;
  while ((match = pattern.exec(markdown || ""))) {
    const source = match[1] || "";
    if (!source || /^(?:https?:|data:|blob:|#|\/\/)/i.test(source)) {
      continue;
    }
    if (/^(?:[a-zA-Z]:[\\/]|\\\\|file:)/.test(source)) {
      continue;
    }
    return true;
  }
  return false;
}

function warnUnmappedRelativeImages() {
  if (state.relativeImageWarningShown || !hasUnmappedRelativeImage(elements.editor.value)) {
    return;
  }
  state.relativeImageWarningShown = true;
  const message = "当前没有文稿目录，相对路径图片可能无法显示。请拖入文件或使用「选择文件」重新打开。";
  setExportStatus(message, "partial");
  showToast(message, "warning", 7000);
}

function isCurrentRenderRequest(requestId) {
  return requestId === state.latestRenderRequestId ||
    requestId === state.pendingExportRequestId;
}

function previewDebounceMs(markdown) {
  const text = markdown || "";
  const length = text.length;
  const fenceCount = (text.match(/```/g) || []).length;
  if (length < 20000) {
    return 260;
  }
  if (length >= 80000 || fenceCount >= 20) {
    return 1200;
  }
  return 600;
}

function ensureMermaidInitialized() {
  if (!window.mermaid) {
    throw new Error("Mermaid 图表组件尚未就绪。");
  }
  if (state.mermaidInitialized) {
    return;
  }

  window.mermaid.initialize({
    startOnLoad: false,
    securityLevel: "strict",
    suppressErrorRendering: true,
    theme: "neutral",
    htmlLabels: false,
    maxTextSize: 100000,
    maxEdges: 500,
    secure: [
      "secure",
      "securityLevel",
      "startOnLoad",
      "maxTextSize",
      "maxEdges",
      "suppressErrorRendering",
      "theme",
      "themeCSS",
      "themeVariables",
      "fontFamily",
      "altFontFamily",
      "htmlLabels"
    ],
    flowchart: {
      useMaxWidth: true,
      htmlLabels: false
    }
  });
  state.mermaidInitialized = true;
}

function sanitizeMermaidSvg(svg) {
  const purified = window.DOMPurify.sanitize(svg, mermaidSanitizeConfig());
  return hardenSvgMarkup(purified);
}

function compactErrorMessage(error) {
  const rawMessage = error && error.message ? error.message : String(error || "未知错误");
  const compactMessage = rawMessage.replace(/\s+/g, " ").trim();
  return compactMessage.length > 240
    ? `${compactMessage.slice(0, 237)}…`
    : compactMessage;
}

function installMathExtensions() {
  if (state.mathInitialized ||
      !window.marked ||
      typeof window.marked.use !== "function") {
    return;
  }

  window.marked.use({ extensions: buildMathExtensions(encodeUtf8Base64) });
  state.mathInitialized = true;
}

// 把 Marked 产出的公式占位符与 ```math 围栏交给 KaTeX 渲染。
// 公式在 DOMPurify 净化之后才生成，因此 KaTeX 的 MathML 与行内样式不会被清理掉。
function renderMathElements(container) {
  let failures = 0;

  const targets = Array.from(container.querySelectorAll("span.md-math[data-math]"));
  for (const fence of container.querySelectorAll("pre > code.language-math")) {
    const sourceBlock = fence.parentElement;
    if (!sourceBlock) {
      continue;
    }

    const fenceNode = document.createElement("span");
    fenceNode.className = "md-math";
    fenceNode.setAttribute("data-display", "1");
    fenceNode.setAttribute("data-math", encodeUtf8Base64(fence.textContent || ""));
    fenceNode.textContent = fence.textContent || "";
    sourceBlock.replaceWith(fenceNode);
    targets.push(fenceNode);
  }

  for (const node of targets) {
    const encoded = node.getAttribute("data-math") || "";
    const display = node.getAttribute("data-display") === "1";
    const rawText = node.textContent || "";
    const source = encoded ? decodeUtf8Base64(encoded) : rawText;

    const wrapper = document.createElement(display ? "div" : "span");
    wrapper.className = display ? "math-display" : "math-inline";

    try {
      if (!window.katex || typeof window.katex.render !== "function") {
        throw new Error("KaTeX 数学公式组件尚未就绪。");
      }

      window.katex.render(source, wrapper, {
        displayMode: display,
        throwOnError: true,
        strict: "ignore",
        trust: false,
        output: "htmlAndMathml"
      });
      node.replaceWith(wrapper);
    } catch (error) {
      failures += 1;
      const fallback = document.createElement(display ? "div" : "span");
      fallback.className = display ? "math-display math-error" : "math-error";
      const sourceCode = document.createElement("code");
      sourceCode.className = "math-source";
      sourceCode.textContent = rawText.trim() ||
        (display ? `$$${source}$$` : `$${source}$`);
      sourceCode.title = compactErrorMessage(error);
      fallback.appendChild(sourceCode);
      node.replaceWith(fallback);
    }
  }

  return failures;
}

// 超宽显示公式按比例下缩（复用界面既有的 zoom 方案），避免打印时被横向裁切。
function fitDisplayMath() {
  for (const block of elements.preview.querySelectorAll(".math-display")) {
    block.style.zoom = "";
    const available = block.clientWidth;
    const required = block.scrollWidth;
    if (!available || required <= available) {
      continue;
    }
    block.style.zoom = Math.max(0.55, available / required).toFixed(3);
  }
}

function fitDisplayMathForPrint() {
  const formulas = elements.preview.querySelectorAll(".math-display:not(.math-error)");
  if (!formulas.length) {
    return;
  }

  elements.paper.dataset.measuringPrint = "";
  try {
    for (const formula of formulas) {
      const available = formula.clientWidth;
      let required = formula.scrollWidth;
      const tag = formula.querySelector(".katex-html > .tag");
      if (tag) {
        const terms = formula.querySelectorAll(".katex-html > .base");
        if (terms.length) {
          const left = terms[0].getBoundingClientRect().left;
          const right = terms[terms.length - 1].getBoundingClientRect().right;
          // Keep the expression centered with room for the absolute-positioned tag.
          const tagSpace = tag.getBoundingClientRect().width + 8;
          required = Math.max(required, Math.ceil(right - left + 2 * tagSpace));
        }
      }
      if (available > 1 && required > available) {
        // Keep one CSS pixel for rounding when Chromium paginates the PDF.
        formula.style.setProperty("--print-math-zoom", (available - 1) / required);
      } else {
        formula.style.removeProperty("--print-math-zoom");
      }
    }
  } finally {
    delete elements.paper.dataset.measuringPrint;
  }
}

function scheduleFitDisplayMath() {
  if (state.fitFrame) {
    return;
  }
  state.fitFrame = window.requestAnimationFrame(() => {
    state.fitFrame = 0;
    fitDisplayMath();
  });
}

function renderMermaidPlaceholders(container) {
  const blocks = Array.from(container.querySelectorAll("pre > code.language-mermaid"));
  let count = 0;
  for (const block of blocks) {
    const sourceBlock = block.parentElement;
    if (!sourceBlock) {
      continue;
    }
    const figure = document.createElement("figure");
    figure.className = "mermaid-diagram mermaid-pending";
    const note = document.createElement("div");
    note.className = "mermaid-placeholder";
    note.textContent = "图表将在停止输入后渲染";
    figure.appendChild(note);
    sourceBlock.replaceWith(figure);
    count += 1;
  }
  return count;
}

async function renderMermaidBlocks(container, requestId) {
  const blocks = Array.from(container.querySelectorAll("pre > code.language-mermaid"));
  if (!blocks.length) {
    return { cancelled: false, failures: 0, deferred: 0 };
  }

  ensureMermaidInitialized();
  let failures = 0;

  for (const [index, block] of blocks.entries()) {
    if (!isCurrentRenderRequest(requestId)) {
      return { cancelled: true, failures, deferred: 0 };
    }

    const source = block.textContent || "";
    const sourceBlock = block.parentElement;
    if (!sourceBlock) {
      continue;
    }

    const figure = document.createElement("figure");
    figure.className = "mermaid-diagram";

    try {
      if (!source.trim()) {
        throw new Error("Mermaid 图表内容为空。");
      }

      const diagramId = `inkstone-mermaid-${requestId}-${index}`;
      const { svg } = await window.mermaid.render(diagramId, source);
      if (!isCurrentRenderRequest(requestId)) {
        return { cancelled: true, failures, deferred: 0 };
      }

      const svgContainer = document.createElement("div");
      svgContainer.className = "mermaid-svg";
      svgContainer.innerHTML = sanitizeMermaidSvg(svg);
      if (!svgContainer.querySelector("svg")) {
        throw new Error("Mermaid 返回的 SVG 未通过安全检查。");
      }

      figure.appendChild(svgContainer);
      sourceBlock.replaceWith(figure);
    } catch (error) {
      failures += 1;
      const errorNotice = document.createElement("div");
      errorNotice.className = "mermaid-error";
      errorNotice.textContent = `Mermaid 图表渲染失败：${compactErrorMessage(error)}`;
      sourceBlock.classList.add("mermaid-source-fallback");
      sourceBlock.replaceWith(figure);
      figure.append(errorNotice, sourceBlock);
    }
  }

  return { cancelled: false, failures, deferred: 0 };
}

async function renderMarkdown(markdown, requestId, options) {
  if (!window.marked || !window.DOMPurify) {
    throw new Error("Markdown 渲染组件尚未就绪。");
  }

  const renderMermaid = !options || options.renderMermaid !== false;
  installMathExtensions();
  const rendered = window.marked.parse(markdown || "", {
    gfm: true,
    breaks: false
  });
  const sanitized = hardenPreviewHtml(window.DOMPurify.sanitize(rendered, markdownSanitizeConfig()));
  const container = document.createElement("div");
  container.innerHTML = sanitized;
  mapRelativeImageSources(container);

  let mermaidResult = { cancelled: false, failures: 0, deferred: 0 };
  if (renderMermaid) {
    mermaidResult = await renderMermaidBlocks(container, requestId);
  } else {
    mermaidResult.deferred = renderMermaidPlaceholders(container);
  }
  if (mermaidResult.cancelled || !isCurrentRenderRequest(requestId)) {
    return {
      html: "",
      cancelled: true,
      failedDiagrams: 0,
      failedFormulas: 0,
      deferredDiagrams: 0
    };
  }

  const failedFormulas = renderMathElements(container);
  return {
    html: container.innerHTML,
    cancelled: false,
    failedDiagrams: mermaidResult.failures,
    failedFormulas,
    deferredDiagrams: mermaidResult.deferred || 0
  };
}

function scheduleDeferredMermaid() {
  window.clearTimeout(state.deferredMermaidTimer);
  state.deferredMermaidTimer = window.setTimeout(() => {
    if (state.exportInProgress) {
      state.renderAfterExport = true;
      return;
    }
    requestRender(false, { renderMermaid: true });
  }, 750);
}

function scheduleRender() {
  updateCount();
  window.clearTimeout(state.renderTimer);
  window.clearTimeout(state.deferredMermaidTimer);
  if (state.exportInProgress) {
    state.renderAfterExport = true;
    return;
  }
  if (state.pendingExportRequestId === 0) {
    state.latestRenderRequestId += 1;
  }
  const delay = previewDebounceMs(elements.editor.value);
  state.renderTimer = window.setTimeout(() => {
    requestRender(false, { renderMermaid: false });
  }, delay);
}

async function requestRender(forExport, options) {
  window.clearTimeout(state.renderTimer);
  const renderMermaid = Boolean(forExport) || !options || options.renderMermaid !== false;
  if (forExport) {
    window.clearTimeout(state.deferredMermaidTimer);
  }
  if (!forExport && state.exportInProgress) {
    state.renderAfterExport = true;
    return;
  }

  const requestId = ++state.latestRenderRequestId;
  if (forExport) {
    state.pendingExportRequestId = requestId;
    state.exportInProgress = true;
    beginExportUi("正在准备排版…");
    warnUnmappedRelativeImages();
  }

  try {
    if (forExport && /```mermaid\b/i.test(elements.editor.value || "")) {
      setExportBusy(true, "正在绘制图表…");
    }
    const renderResult = await renderMarkdown(elements.editor.value, requestId, { renderMermaid });
    if (renderResult.cancelled) {
      return;
    }
    if (requestId !== state.latestRenderRequestId &&
        requestId !== state.pendingExportRequestId) {
      return;
    }
    elements.preview.innerHTML = renderResult.html || '<div class="empty-preview">文稿为空</div>';
    if (forExport) {
      fitDisplayMath();
    } else {
      scheduleFitDisplayMath();
    }
    if (document.fonts && document.fonts.ready) {
      void document.fonts.ready.then(() => {
        if (requestId === state.latestRenderRequestId ||
            requestId === state.pendingExportRequestId) {
          fitDisplayMath();
        }
      });
    }

    const unrendered = [];
    if (renderResult.failedDiagrams > 0) {
      unrendered.push(`${renderResult.failedDiagrams} 个 Mermaid 图表`);
    }
    if (renderResult.failedFormulas > 0) {
      unrendered.push(`${renderResult.failedFormulas} 个公式`);
    }
    if (unrendered.length && !state.cliMode) {
      showToast(`${unrendered.join("、")}未能渲染，已保留源码。`, "error");
    }

    if (!forExport && !renderMermaid && renderResult.deferredDiagrams > 0) {
      scheduleDeferredMermaid();
    }

    if (forExport) {
      state.pendingExportRequestId = 0;
      const failedImages = await waitForPreviewAssets();
      setExportBusy(true, "正在写入 PDF…");
      const posted = postToHost({
        type: "export-pdf",
        jobId: state.cliJobId || 0,
        paper: elements.paperSelect.value,
        landscape: elements.orientation.value === "landscape",
        margin: elements.margin.value,
        failedImages,
        failedFormulas: renderResult.failedFormulas || 0,
        failedDiagrams: renderResult.failedDiagrams || 0
      });
      if (!posted) {
        finishExportState();
        setExportBusy(false);
      }
    }
  } catch (error) {
    finishExportState();
    setExportBusy(false);
    if (state.cliMode) {
      // 无界面模式：失败必须回传宿主，只靠提示条会永远挂死。
      postToHost({
        type: "export-failed",
        jobId: state.cliJobId || 0,
        messageBase64: encodeUtf8Base64(error.message || "Markdown 渲染失败。")
      });
      return;
    }
    setExportStatus(error.message || "Markdown 渲染失败。", "failed");
    showToast(error.message || "Markdown 渲染失败。", "error");
  }
}

async function waitForImage(image, timeoutMs) {
  if (!image.complete) {
    await new Promise(resolve => {
      let settled = false;
      const finish = () => {
        if (settled) {
          return;
        }
        settled = true;
        window.clearTimeout(timer);
        image.removeEventListener("load", finish);
        image.removeEventListener("error", finish);
        resolve();
      };
      const timer = window.setTimeout(finish, timeoutMs);
      image.addEventListener("load", finish, { once: true });
      image.addEventListener("error", finish, { once: true });
    });
  }

  if (!image.complete || image.naturalWidth === 0) {
    return false;
  }

  if (typeof image.decode === "function") {
    try {
      await Promise.race([
        image.decode(),
        new Promise((_, reject) =>
          window.setTimeout(() => reject(new Error("图片解码超时")), timeoutMs))
      ]);
    } catch (_) {
      return image.complete && image.naturalWidth > 0;
    }
  }

  return true;
}

const katexFontFaces = [
  "1em KaTeX_Main",
  "bold 1em KaTeX_Main",
  "italic 1em KaTeX_Main",
  "bold italic 1em KaTeX_Main",
  "1em KaTeX_Math",
  "italic 1em KaTeX_Math",
  "bold italic 1em KaTeX_Math",
  "1em KaTeX_AMS",
  "1em KaTeX_Caligraphic",
  "bold 1em KaTeX_Caligraphic",
  "1em KaTeX_Fraktur",
  "bold 1em KaTeX_Fraktur",
  "1em KaTeX_SansSerif",
  "italic 1em KaTeX_SansSerif",
  "1em KaTeX_Script",
  "1em KaTeX_Typewriter",
  "1em KaTeX_Size1",
  "1em KaTeX_Size2",
  "1em KaTeX_Size3",
  "1em KaTeX_Size4"
];

// 隐藏窗口下 Chromium 可能暂停 rF（阶段 0 实测当前 Runtime 不会，但作为保险）：
// 与 100 ms 定时器竞速，rAF 不来也能继续。界面模式无可感差异。
function nextFrame() {
  return new Promise(resolve => {
    let settled = false;
    const finish = () => {
      if (settled) {
        return;
      }
      settled = true;
      window.clearTimeout(timer);
      window.cancelAnimationFrame(handle);
      resolve();
    };
    const timer = window.setTimeout(finish, 100);
    const handle = window.requestAnimationFrame(finish);
  });
}

async function waitForPreviewAssets() {
  const images = Array.from(elements.preview.querySelectorAll("img"));
  setExportBusy(true, images.length ? `正在加载图片（${images.length}）…` : "正在准备页面…");

  const results = await Promise.all(images.map(image => waitForImage(image, 15000)));
  if (document.fonts && document.fonts.load &&
      elements.preview.querySelector(".katex")) {
    await Promise.all(katexFontFaces.map(face =>
      document.fonts.load(face).catch(() => null)));
  }
  if (document.fonts && document.fonts.ready) {
    await document.fonts.ready;
  }
  await nextFrame();
  await nextFrame();

  // Print measurements must use the final fonts and paper width.
  fitDisplayMathForPrint();

  return results.filter(loaded => !loaded).length;
}
