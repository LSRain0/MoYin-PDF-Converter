// 宿主发来的消息以打包字符串为准（PostWebMessageAsString）：
//   host-ready
//   drop-hover|1
//   drop-fallback
//   document-loaded|nameB64|markdownB64|mappedFlag|assetRevision
//   cli-job|jobId|optionsB64|nameB64|markdownB64|assetRevision
//   export-state|busy|success|cancelled|messageB64|pathB64|outcome
//   error|messageB64
// Base64 字母表不含 "|"。CODE-01 的完整 JSON 协议不在本次范围。
// 对象形态只归一成同一种记录，避免再写第二套导出/载入分支；render-result 不是宿主协议。

export function decodeUtf8Base64(value) {
  if (!value) {
    return "";
  }
  try {
    if (typeof Buffer !== "undefined" && Buffer && typeof Buffer.from === "function") {
      return Buffer.from(String(value), "base64").toString("utf8");
    }
    const binary = atob(String(value));
    const bytes = Uint8Array.from(binary, character => character.charCodeAt(0));
    return new TextDecoder().decode(bytes);
  } catch (error) {
    return "";
  }
}

const INVALID_HOST_MESSAGE = "宿主消息无法识别，已忽略。";

function flag(value) {
  return value === "1" || value === 1 || value === true;
}

function bit(value) {
  return value === "0" || value === "1";
}

function invalidHostMessage() {
  return { kind: "invalid", message: INVALID_HOST_MESSAGE };
}

function parsePackedHostMessage(raw) {
  const fields = String(raw).split("|");
  const type = (fields[0] || "").trim();
  switch (type) {
    case "host-ready":
      if (fields.length >= 2 && fields[1] === "cli") {
        return { kind: "host-ready", cli: true };
      }
      return { kind: "host-ready" };
    case "cli-job":
      if (fields.length < 5) {
        return invalidHostMessage();
      }
      let options = null;
      try {
        options = JSON.parse(decodeUtf8Base64(fields[2] || ""));
      } catch (error) {
        return invalidHostMessage();
      }
      if (!options || typeof options !== "object" || Array.isArray(options)) {
        return invalidHostMessage();
      }
      const jobId = Number.parseInt(fields[1], 10);
      if (!Number.isInteger(jobId) || jobId < 0) {
        return invalidHostMessage();
      }
      return {
        kind: "cli-job",
        jobId,
        options,
        name: decodeUtf8Base64(fields[3] || ""),
        markdown: decodeUtf8Base64(fields[4] || ""),
        ...(fields[5] && { assetRevision: fields[5] })
      };
    case "drop-hover":
      if (fields.length < 2 || !bit(fields[1])) {
        return invalidHostMessage();
      }
      return { kind: "drop-hover", hovering: fields[1] === "1" };
    case "drop-fallback":
      return { kind: "drop-fallback" };
    case "document-loaded":
      if (fields.length < 4 || !bit(fields[3])) {
        return invalidHostMessage();
      }
      return {
        kind: "document-loaded",
        name: decodeUtf8Base64(fields[1] || ""),
        markdown: decodeUtf8Base64(fields[2] || ""),
        assetsMapped: fields[3] === "1",
        ...(fields[4] && { assetRevision: fields[4] })
      };
    case "export-state":
      if (fields.length < 7 || !bit(fields[1]) || !bit(fields[2]) || !bit(fields[3])) {
        return invalidHostMessage();
      }
      return {
        kind: "export-state",
        busy: fields[1] === "1",
        success: fields[2] === "1",
        cancelled: fields[3] === "1",
        message: decodeUtf8Base64(fields[4] || ""),
        path: decodeUtf8Base64(fields[5] || ""),
        outcome: fields[6] || ""
      };
    case "error":
      if (fields.length < 2) {
        return invalidHostMessage();
      }
      return {
        kind: "error",
        message: decodeUtf8Base64(fields[1] || "")
      };
    default:
      return invalidHostMessage();
  }
}

function parseObjectHostMessage(message) {
  switch (message.type) {
    case "host-ready":
      return { kind: "host-ready" };
    case "drop-hover":
      return { kind: "drop-hover", hovering: flag(message.hovering) };
    case "drop-fallback":
      return { kind: "drop-fallback" };
    case "document-loaded":
      return {
        kind: "document-loaded",
        name: message.name || "",
        markdown: message.markdown || "",
        assetsMapped: Boolean(message.assetsMapped ?? message.path),
        ...(message.assetRevision && { assetRevision: message.assetRevision })
      };
    case "export-state":
      return {
        kind: "export-state",
        busy: Boolean(message.busy),
        success: Boolean(message.success),
        cancelled: Boolean(message.cancelled),
        message: message.message || "",
        path: message.path || "",
        outcome: message.outcome || ""
      };
    case "error":
      return {
        kind: "error",
        message: message.message || ""
      };
    default:
      return null;
  }
}

// 归一后的记录用 kind，避免和对象消息上的 type 字段混在一起。
// 打包字符串缺字段或类型不明时返回 kind=invalid，由页面弹出错误提示。
// 对象里的 render-result 等死分支返回 null，不进入导出。
export function parseHostMessage(raw) {
  if (typeof raw === "string") {
    if (!raw.trim()) {
      return invalidHostMessage();
    }
    return parsePackedHostMessage(raw);
  }
  if (raw && typeof raw === "object") {
    return parseObjectHostMessage(raw);
  }
  return null;
}
