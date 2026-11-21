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
      elements.hostStatus.classList.add("ready");
      elements.hostStatusText.textContent = "本地转换器已就绪";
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
