// 界面状态与交互。本文件在拼接顺序中最后执行 boot()。

const sampleMarkdown = [
  "# 欢迎使用墨印",
  "",
  "墨印是一款轻量、离线的 **Markdown 转 PDF** 工具。你可以在左侧直接修改内容，并在右侧查看接近最终效果的纸张预览。",
  "",
  "> 从资源管理器拖入 Markdown，或点击选择文件。两种方式都会按文件所在目录加载相对路径图片。",
  "",
  "## 使用提示",
  "",
  "- 拖入与「选择文件」都会记住文稿所在文件夹，因此 `images/a.png` 这类相对路径图片可以显示。若某次拖放没有拿到路径，界面会提示改用「选择文件」。",
  "- 原始 HTML 不会渲染，只会按 Markdown 显示文本。",
  "- 货币金额如 $100 与 $200 会保持原文，避免被当成公式。行内公式请写成 $E = mc^2$。",
  "- Mermaid 节点标签里的公式不会排版，标签保持原文。",
  "",
  "## 支持的内容",
  "",
  "- 标题、段落与引用",
  "- 有序列表和无序列表",
  "- 表格、代码块与本地图片",
  "- 数学公式，例如 $E = mc^2$",
  "- A4 / Letter、横向 / 纵向",
  "",
  "| 特性 | 状态 |",
  "| --- | --- |",
  "| 本地转换 | ✓ |",
  "| 实时预览 | ✓ |",
  "| 一键导出 | ✓ |",
  "",
  "$$",
  "\\int_{0}^{1} x^{2}\\,\\mathrm{d}x = \\frac{1}{3}",
  "$$",
  "",
  "```js",
  "const document = 'Markdown';",
  "const result = printToPdf(document);",
  "```",
  "",
  "你的文稿只在本机处理，不会上传到任何服务器。"
].join("\n");

const elements = {
  hostStatus: document.getElementById("hostStatus"),
  hostStatusText: document.getElementById("hostStatusText"),
  dropZone: document.getElementById("dropZone"),
  fileName: document.getElementById("fileName"),
  previewFileName: document.getElementById("previewFileName"),
  paperFileName: document.getElementById("paperFileName"),
  editor: document.getElementById("editor"),
  editorCount: document.getElementById("editorCount"),
  theme: document.getElementById("themeSelect"),
  paperSelect: document.getElementById("paperSelect"),
  orientation: document.getElementById("orientationSelect"),
  margin: document.getElementById("marginSelect"),
  accentName: document.getElementById("accentName"),
  accentSwatches: Array.from(document.querySelectorAll(".color-swatch")),
  exportButton: document.getElementById("exportButton"),
  exportButtonText: document.getElementById("exportButtonText"),
  exportLive: document.getElementById("exportLive"),
  revealExport: document.getElementById("revealExportButton"),
  exportStatus: document.getElementById("exportStatus"),
  paper: document.getElementById("paper"),
  preview: document.getElementById("preview"),
  zoomOut: document.getElementById("zoomOut"),
  zoomIn: document.getElementById("zoomIn"),
  zoomValue: document.getElementById("zoomValue"),
  toast: document.getElementById("toast")
};

const state = {
  hostReady: false,
  cliMode: false,
  cliJobId: 0,
  renderTimer: 0,
  deferredMermaidTimer: 0,
  fitFrame: 0,
  latestRenderRequestId: 0,
  pendingExportRequestId: 0,
  exportInProgress: false,
  renderAfterExport: false,
  assetsMapped: false,
  assetRevision: "",
  relativeImageWarningShown: false,
  pendingDroppedFile: null,
  lastExportPath: "",
  mermaidInitialized: false,
  mathInitialized: false,
  zoom: 0.72,
  toastTimer: 0
};

function updateDocumentName(name) {
  const safeName = name || "未命名.md";
  elements.fileName.textContent = safeName;
  elements.previewFileName.textContent = safeName;
  elements.paperFileName.textContent = safeName;
}

function updateCount() {
  elements.editorCount.textContent = `${elements.editor.value.length.toLocaleString("zh-CN")} 字符`;
}

function syncPaperSettings() {
  elements.paper.dataset.theme = elements.theme.value;
  elements.paper.dataset.paper = elements.paperSelect.value;
  elements.paper.dataset.orientation = elements.orientation.value;
  elements.paper.dataset.margin = elements.margin.value;
}

function selectAccent(swatch) {
  if (!swatch) {
    return;
  }

  for (const item of elements.accentSwatches) {
    item.setAttribute("aria-pressed", String(item === swatch));
  }
  elements.paper.style.setProperty("--doc-accent", swatch.dataset.value);
  elements.accentName.textContent = swatch.dataset.name;
}

function setZoom(nextZoom) {
  state.zoom = Math.min(1, Math.max(0.4, nextZoom));
  elements.paper.style.setProperty("--preview-zoom", state.zoom.toFixed(2));
  elements.zoomValue.textContent = `${Math.round(state.zoom * 100)}%`;
  fitDisplayMath();
}

function setExportBusy(isBusy, text) {
  const busy = Boolean(isBusy);
  elements.exportButton.disabled = busy;
  elements.exportButton.setAttribute("aria-busy", busy ? "true" : "false");
  const label = text || (busy ? "正在生成…" : "导出 PDF");
  elements.exportButtonText.textContent = label;
  if (elements.exportLive) {
    elements.exportLive.textContent = busy ? label : "";
  }
}

function setExportStatus(message, outcome) {
  if (!elements.exportStatus) {
    return;
  }
  if (!message) {
    elements.exportStatus.hidden = true;
    elements.exportStatus.textContent = "";
    elements.exportStatus.removeAttribute("data-outcome");
    return;
  }
  elements.exportStatus.hidden = false;
  elements.exportStatus.dataset.outcome = outcome || "";
  elements.exportStatus.textContent = message;
}

function showReveal(enabled) {
  if (!elements.revealExport) {
    return;
  }
  elements.revealExport.hidden = !enabled;
}

function hideReveal() {
  showReveal(false);
  state.lastExportPath = "";
}

function beginExportUi(text) {
  hideReveal();
  setExportStatus("", "");
  setExportBusy(true, text || "正在准备排版…");
}

function finishExportState() {
  state.pendingExportRequestId = 0;
  state.exportInProgress = false;
  if (state.renderAfterExport) {
    state.renderAfterExport = false;
    requestRender(false);
  }
}

function applyExportState(update) {
  const busy = Boolean(update.busy);
  const success = Boolean(update.success);
  const cancelled = Boolean(update.cancelled);
  const message = update.message || "";
  const path = update.path || "";
  const outcome = update.outcome || (cancelled
    ? "cancelled"
    : success
      ? "success"
      : busy
        ? "writing"
        : "failed");

  if (busy) {
    setExportBusy(true, message || "正在写入 PDF…");
    return;
  }

  setExportBusy(false);
  if (cancelled || outcome === "cancelled") {
    finishExportState();
    hideReveal();
    const cancelMessage = message || "已取消导出，未写入文件。";
    setExportStatus(cancelMessage, "cancelled");
    showToast(cancelMessage, "info", 5000);
    return;
  }

  if (success && outcome !== "failed") {
    const partial = outcome === "partial";
    finishExportState();
    state.lastExportPath = path;
    setExportStatus(message || (partial ? "PDF 已生成，但有图片未能加载。" : "PDF 已生成"), partial ? "partial" : "success");
    showReveal(Boolean(path));
    showToast(message || "PDF 已生成", partial ? "warning" : "success", 7000);
    return;
  }

  finishExportState();
  hideReveal();
  const failureMessage = message || "PDF 生成失败。";
  setExportStatus(failureMessage, "failed");
  showToast(failureMessage, "error", 7000);
}

function showToast(message, kind = "success", durationMs = 4200) {
  window.clearTimeout(state.toastTimer);
  const assertive = kind === "error";
  elements.toast.className = `toast ${kind} show`;
  elements.toast.setAttribute("role", assertive ? "alert" : "status");
  elements.toast.setAttribute("aria-live", assertive ? "assertive" : "polite");
  elements.toast.setAttribute("aria-atomic", "true");
  elements.toast.textContent = message;
  state.toastTimer = window.setTimeout(() => {
    elements.toast.classList.remove("show");
  }, durationMs);
}

function isMarkdownFileName(name) {
  return /\.(md|markdown|txt)$/i.test(name || "");
}

async function importDroppedFileWithoutMapping(file) {
  try {
    const markdown = await file.text();
    state.assetsMapped = false;
    state.assetRevision = "";
    state.relativeImageWarningShown = false;
    updateDocumentName(file.name);
    elements.editor.value = markdown;
    updateCount();
    postToHost({
      type: "set-document-name",
      nameBase64: encodeUtf8Base64(file.name || "")
    });
    await requestRender(false);
    if (hasUnmappedRelativeImage(markdown)) {
      state.relativeImageWarningShown = true;
      showToast("文稿已载入，但这次拖放没有拿到文件路径，相对路径图片无法显示。请改用「选择文件」。", "warning", 7000);
    } else {
      showToast("文稿已载入");
    }
  } catch (error) {
    showToast(`文件读取失败：${error.message}`, "error");
  }
}

async function importDroppedFile(file) {
  if (!file || !isMarkdownFileName(file.name)) {
    showToast("请选择 .md、.markdown 或 .txt 文件。", "error");
    return;
  }

  try {
    if (postDroppedFileToHost(file)) {
      return;
    }
  } catch (error) {
    state.pendingDroppedFile = null;
  }
  await importDroppedFileWithoutMapping(file);
}

function pickMarkdownFile(fileList) {
  const files = Array.from(fileList || []);
  return files.find(file => isMarkdownFileName(file.name)) || null;
}

function boot() {
  elements.editor.value = sampleMarkdown;
  updateCount();
  syncPaperSettings();
  selectAccent(elements.accentSwatches.find(item => item.getAttribute("aria-pressed") === "true"));
  setZoom(state.zoom);

  elements.dropZone.addEventListener("click", () => postToHost({ type: "select-file" }));
  elements.dropZone.addEventListener("keydown", event => {
    if (event.key === "Enter" || event.key === " ") {
      event.preventDefault();
      postToHost({ type: "select-file" });
    }
  });

  let fileDragDepth = 0;
  const isFileDrag = event =>
    Boolean(event.dataTransfer && Array.from(event.dataTransfer.types || []).includes("Files"));

  window.addEventListener("dragenter", event => {
    if (!isFileDrag(event)) {
      return;
    }
    event.preventDefault();
    fileDragDepth += 1;
    elements.dropZone.classList.add("dragging");
  });

  window.addEventListener("dragover", event => {
    if (!isFileDrag(event)) {
      return;
    }
    event.preventDefault();
    if (event.dataTransfer) {
      event.dataTransfer.dropEffect = "copy";
    }
  });

  window.addEventListener("dragleave", event => {
    if (!isFileDrag(event)) {
      return;
    }
    fileDragDepth = Math.max(0, fileDragDepth - 1);
    if (fileDragDepth === 0) {
      elements.dropZone.classList.remove("dragging");
    }
  });

  window.addEventListener("drop", event => {
    if (!(event.dataTransfer && event.dataTransfer.files && event.dataTransfer.files.length)) {
      return;
    }
    event.preventDefault();
    fileDragDepth = 0;
    elements.dropZone.classList.remove("dragging");
    const file = pickMarkdownFile(event.dataTransfer.files);
    if (!file) {
      showToast("请选择 .md、.markdown 或 .txt 文件。", "error");
      return;
    }
    importDroppedFile(file);
  });

  elements.editor.addEventListener("input", scheduleRender);
  elements.theme.addEventListener("change", syncPaperSettings);
  elements.paperSelect.addEventListener("change", syncPaperSettings);
  elements.orientation.addEventListener("change", syncPaperSettings);
  elements.margin.addEventListener("change", syncPaperSettings);
  for (const swatch of elements.accentSwatches) {
    swatch.addEventListener("click", () => selectAccent(swatch));
    swatch.addEventListener("keydown", event => {
      if (event.key !== "ArrowRight" && event.key !== "ArrowLeft") {
        return;
      }
      event.preventDefault();
      const swatches = elements.accentSwatches;
      const index = swatches.indexOf(swatch);
      if (index < 0 || swatches.length === 0) {
        return;
      }
      const offset = event.key === "ArrowRight" ? 1 : -1;
      const next = swatches[(index + offset + swatches.length) % swatches.length];
      next.focus();
    });
  }
  elements.zoomOut.addEventListener("click", () => setZoom(state.zoom - 0.08));
  elements.zoomIn.addEventListener("click", () => setZoom(state.zoom + 0.08));
  elements.exportButton.addEventListener("click", () => requestRender(true));
  elements.revealExport.addEventListener("click", () => {
    if (elements.revealExport.hidden) {
      return;
    }
    postToHost({ type: "reveal-export" });
  });

  let previewLinkNoticeAt = 0;
  const keepPreviewLinkInDocument = event => {
    const target = event.target;
    const element = target && target.nodeType === 1 ? target : target && target.parentElement;
    if (!element || typeof element.closest !== "function") {
      return;
    }
    const link = element.closest("a");
    if (!link || !elements.preview.contains(link)) {
      return;
    }
    event.preventDefault();
    event.stopPropagation();
    const now = Date.now();
    if (now - previewLinkNoticeAt < 500) {
      return;
    }
    previewLinkNoticeAt = now;
    showToast("链接已保留在 PDF 中。", "success");
  };
  for (const eventName of ["pointerdown", "click", "auxclick"]) {
    elements.preview.addEventListener(eventName, keepPreviewLinkInDocument, true);
  }

  if (window.chrome && window.chrome.webview) {
    window.chrome.webview.addEventListener("message", handleHostMessage);
    postToHost({ type: "ready" });
  } else {
    elements.hostStatusText.textContent = "请从桌面程序打开";
    elements.preview.innerHTML = '<div class="empty-preview">等待本地转换器渲染 Markdown</div>';
  }
}

boot();
