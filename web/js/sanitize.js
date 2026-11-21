// Markdown 预览的净化配置，以及 Mermaid SVG 渲染后的二次剥离。
// 不开启原始 HTML：不加任意标签白名单（PROD-02 未批）。
// 相对路径、file: 与 Windows 路径必须留下，图片改写发生在净化之后。
// CSP 的 img-src 仍保留 http:，见 index.html；这里不收紧明文图片。
// script-src 只留 'unsafe-inline'，不得再放宽到远程脚本。

export const MARKDOWN_URI_REGEXP = new RegExp(
  "^(?:" +
    "https:\\/\\/md-assets\\.local(?:\\/|\\?|#|$)[^\\s]*" +
    "|(?:https?|mailto|file):[^\\s]*" +
    "|(?:[a-z]:[\\\\/]|\\\\\\\\)[^\\s]*" +
    "|(?!\\/\\/)(?![\\w+.-]*:)[^\\s]+" +
  ")$",
  "i"
);

export function isAllowedMarkdownUri(value) {
  const text = String(value || "").trim();
  if (!text || isDangerousUri(text)) {
    return false;
  }
  return MARKDOWN_URI_REGEXP.test(text);
}

export function markdownSanitizeConfig() {
  return {
    USE_PROFILES: { html: true },
    ALLOW_UNKNOWN_PROTOCOLS: false,
    FORBID_TAGS: ["script", "iframe", "object", "form", "base"],
    ADD_ATTR: ["data-math", "data-display"],
    ALLOWED_URI_REGEXP: MARKDOWN_URI_REGEXP
  };
}

export function mermaidSanitizeConfig() {
  return {
    USE_PROFILES: { svg: true, svgFilters: true },
    ALLOW_UNKNOWN_PROTOCOLS: false,
    ADD_TAGS: ["style"],
    FORBID_TAGS: ["script", "iframe", "object", "form", "base", "foreignObject"]
  };
}

function safeCodePoint(code) {
  if (!Number.isFinite(code) || code < 0 || code > 0x10ffff) {
    return "";
  }
  try {
    return String.fromCodePoint(code);
  } catch (error) {
    return "";
  }
}

function normalizeUriForCheck(value) {
  return String(value || "")
    .replace(/&#x([0-9a-f]+);?/gi, (_, hex) => safeCodePoint(parseInt(hex, 16)))
    .replace(/&#(\d+);?/g, (_, dec) => safeCodePoint(parseInt(dec, 10)))
    .replace(/&colon;/gi, ":")
    .replace(/&tab;|&newline;/gi, "")
    .replace(/[\u0000-\u0020]+/g, "");
}

function isDangerousUri(value) {
  return /^(?:javascript|data|vbscript):/i.test(normalizeUriForCheck(value));
}

function stripElements(html, tagName) {
  const name = String(tagName);
  const paired = new RegExp("<" + name + "\\b[^>]*>[\\s\\S]*?<\\/" + name + "\\s*>", "gi");
  const orphan = new RegExp("<" + name + "\\b[^>]*\\/?>", "gi");
  let current = String(html || "");
  let guard = 0;
  let previous;
  do {
    previous = current;
    current = current.replace(paired, "");
    guard += 1;
  } while (current !== previous && guard < 20);
  return current.replace(orphan, "");
}

function stripEventAttributes(html) {
  return String(html || "").replace(
    /\son[a-z]+\s*=\s*(?:"[^"]*"|'[^']*'|[^\s"'=<>`]+)/gi,
    ""
  );
}

function attributeValueIsDangerous(name, value) {
  if (name === "srcset") {
    return value.split(",").some(part => {
      const candidate = (part.trim().split(/\s+/)[0]) || "";
      return candidate && isDangerousUri(candidate);
    });
  }
  return isDangerousUri(value);
}

function stripDangerousUrlAttributes(html) {
  return String(html || "").replace(
    /\s(?:xlink:href|formaction|srcset|href|src|action)\s*=\s*(?:"[^"]*"|'[^']*'|[^\s"'=<>`]+)/gi,
    match => {
      const equalsAt = match.indexOf("=");
      const rawValue = match.slice(equalsAt + 1).trim().replace(/^['"]|['"]$/g, "");
      const name = match.slice(0, equalsAt).trim().toLowerCase();
      return attributeValueIsDangerous(name, rawValue) ? "" : match;
    }
  );
}

function hardenMarkup(html, tagNames) {
  let current = String(html || "");
  for (const tagName of tagNames) {
    current = stripElements(current, tagName);
  }
  current = stripEventAttributes(current);
  return stripDangerousUrlAttributes(current);
}

export function hardenPreviewHtml(html) {
  return hardenMarkup(html, [
    "script",
    "iframe",
    "object",
    "form",
    "base",
    "foreignObject",
    "style"
  ]);
}

export function hardenSvgMarkup(html) {
  return hardenMarkup(html, [
    "script",
    "iframe",
    "object",
    "form",
    "base",
    "foreignObject"
  ]);
}
