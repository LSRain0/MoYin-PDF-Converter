// 宿主消息。打包字符串经 parseHostMessage 收成一种记录后再应用。
// 与 render.js / app.js 拼进同一个函数作用域。

function postToHost(payload) {
  if (window.chrome && window.chrome.webview) {
    window.chrome.webview.postMessage(payload);
    return true;
  }
  showToast("当前页面需要从墨印桌面程序中打开。", "error");
  return false;
}

function encodeUtf8Base64(value) {
  const bytes = new TextEncoder().encode(value || "");
  let binary = "";
  for (const byte of bytes) {
    binary += String.fromCharCode(byte);
  }
  return window.btoa(binary);
}

function postDroppedFileToHost(file) {
  if (!(window.chrome && window.chrome.webview &&
      typeof window.chrome.webview.postMessageWithAdditionalObjects === "function")) {
    return false;
  }
  state.pendingDroppedFile = file;
  window.chrome.webview.postMessageWithAdditionalObjects(
    { type: "open-dropped-file", nameBase64: encodeUtf8Base64(file.name || "") },
    [file]
  );
  return true;
}

async function applyParsedHostMessage(parsed) {
  if (!parsed || !parsed.kind) {
    return;
  }

  switch (parsed.kind) {
    case "host-ready":
      state.hostReady = true;
      state.cliMode = Boolean(parsed.cli);
      elements.hostStatus.classList.add("ready");
      elements.hostStatusText.textContent = "本地转换器已就绪";
      if (state.cliMode) {
        // CLI 模式不渲染欢迎稿，等 cli-job 到达。
        break;
      }
      await requestRender(false);
      break;
    case "drop-hover":
      elements.dropZone.classList.toggle("dragging", parsed.hovering);
      break;
    case "drop-fallback": {
      const file = state.pendingDroppedFile;
      state.pendingDroppedFile = null;
      if (file) {
        await importDroppedFileWithoutMapping(file);
      }
      break;
    }
    case "document-loaded":
      state.pendingDroppedFile = null;
      state.assetsMapped = Boolean(parsed.assetsMapped);
      state.assetRevision = parsed.assetRevision || "";
      state.relativeImageWarningShown = false;
      updateDocumentName(parsed.name);
      elements.editor.value = parsed.markdown || "";
      updateCount();
      await requestRender(false);
      showToast(state.assetsMapped
        ? "文稿已载入，已关联所在文件夹。"
        : "文稿已载入");
      break;
    case "export-state":
      applyExportState(parsed);
      break;
    case "cli-job":
      await runCliJob(parsed);
      break;
    case "error": {
      const errorMessage = parsed.message || "发生了未知错误。";
      finishExportState();
      setExportBusy(false);
      hideReveal();
      setExportStatus(errorMessage, "failed");
      showToast(errorMessage, "error", 7000);
      break;
    }
    case "invalid":
      showToast(parsed.message || "宿主消息无法识别，已忽略。", "error", 7000);
      break;
    default:
      break;
  }
}

async function handleHostMessage(event) {
  await applyParsedHostMessage(parseHostMessage(event ? event.data : null));
}

// 无界面转换任务：应用排版选项，载入文稿，走与界面导出相同的渲染管线。
// 非法取值由宿主在参数解析阶段拒绝，这里不再二次校验。
async function runCliJob(job) {
  const options = job && job.options ? job.options : {};
  state.cliMode = true;
  state.cliJobId = Number.isInteger(job && job.jobId) ? job.jobId : 0;
  state.assetsMapped = true;
  state.assetRevision = job?.assetRevision || "";

  if (options.theme) {
    elements.theme.value = options.theme;
  }
  if (options.paper) {
    elements.paperSelect.value = options.paper;
  }
  if (options.orientation) {
    elements.orientation.value = options.orientation;
  }
  if (options.margin) {
    elements.margin.value = options.margin;
  }
  if (options.accent) {
    elements.paper.style.setProperty("--doc-accent", options.accent);
  }
  syncPaperSettings();

  updateDocumentName(job && job.name ? job.name : "未命名.md");
  elements.editor.value = (job && job.markdown) || "";
  updateCount();

  await requestRender(true);
}
