// 纯函数：只依赖传入的 base64 编码器。
// tests/math-extension.test.mjs 直接 import 本文件；构建拼进页面时会去掉 export。
// 在 Marked 分词层拦截公式，避免 Markdown 的转义与强调规则破坏 LaTeX 源码
// （例如 \[ ... \] 的反斜杠会被当作转义符吃掉）。

export function buildMathExtensions(encodeBase64) {
        const escapeHtml = value => String(value)
          .replace(/&/g, "&amp;")
          .replace(/</g, "&lt;")
          .replace(/>/g, "&gt;");

        const placeholder = (raw, text, display) =>
          `<span class="md-math" data-display="${display ? 1 : 0}"` +
          ` data-math="${encodeBase64(text)}">${escapeHtml(raw.trim())}</span>`;

        const token = (type, raw, text, display) => ({ type, raw, text, display });

        // 查找闭合定界符：花括号内的定界符不算数（这样 \text{...$x$...} 里的 $ 不会提前收尾），
        // 反斜杠转义同样跳过。规则与 KaTeX 官方 auto-render 的 findEndOfMath 一致。
        const findMathEnd = (src, start, delimiter) => {
          let braceLevel = 0;
          for (let index = start; index < src.length; index += 1) {
            if (braceLevel <= 0 && src.startsWith(delimiter, index)) {
              return index;
            }

            const character = src[index];
            if (character === "\\") {
              index += 1;
            } else if (character === "{") {
              braceLevel += 1;
            } else if (character === "}") {
              braceLevel -= 1;
            }
          }
          return -1;
        };

        // 显示公式必须独占一个块，返回包含行尾换行的 raw 长度；不是独占块则返回 -1。
        const blockEnd = (src, index) => {
          let cursor = index;
          while (src[cursor] === " " || src[cursor] === "\t") {
            cursor += 1;
          }
          if (src[cursor] === "\r" && src[cursor + 1] === "\n") {
            return cursor + 2;
          }
          if (src[cursor] === "\n") {
            return cursor + 1;
          }
          return cursor >= src.length ? cursor : -1;
        };

        // $$ 之后的首个换行/行首空白不计入公式内容（与常见的 $$ 分行写法保持一致的文本）。
        const skipOpeningWhitespace = (src, index) => {
          let cursor = index;
          while (src[cursor] === " " || src[cursor] === "\t") {
            cursor += 1;
          }
          if (src[cursor] === "\r" && src[cursor + 1] === "\n") {
            return cursor + 2;
          }
          if (src[cursor] === "\n") {
            return cursor + 1;
          }
          return cursor;
        };

        const blockStart = src =>
          src.startsWith("$$") || src.startsWith("\\[") ? 0 : undefined;

        const tokenizeBlockMath = src => {
          if (src.startsWith("$$")) {
            const end = findMathEnd(src, 2, "$$");
            const rawEnd = end > 2 ? blockEnd(src, end + 2) : -1;
            if (rawEnd >= 0) {
              const text = src.slice(skipOpeningWhitespace(src, 2), end);
              return token("mathBlock", src.slice(0, rawEnd), text, true);
            }
          }

          if (src.startsWith("\\[")) {
            const end = findMathEnd(src, 2, "\\]");
            const rawEnd = end > 2 ? blockEnd(src, end + 2) : -1;
            if (rawEnd >= 0) {
              return token("mathBlock", src.slice(0, rawEnd), src.slice(2, end), true);
            }
          }

          return undefined;
        };

        const inlineStart = src => {
          const candidates = [src.indexOf("$"), src.indexOf("\\(")]
            .filter(index => index >= 0);
          return candidates.length ? Math.min(...candidates) : undefined;
        };

        const tokenizeInlineMath = src => {
          if (src.startsWith("\\(")) {
            const end = findMathEnd(src, 2, "\\)");
            if (end > 2) {
              return token("mathInline", src.slice(0, end + 2), src.slice(2, end), false);
            }
          }

          if (src.startsWith("$$")) {
            const end = findMathEnd(src, 2, "$$");
            if (end > 2) {
              const text = src.slice(skipOpeningWhitespace(src, 2), end);
              return token("mathInline", src.slice(0, end + 2), text, true);
            }
          }

          // 行内 $...$：不对开头数字设限（$0$、$2\times2$、$120^\circ$ 这类写法很常见），
          // 只用「闭合 $ 后面不接数字、内容不以空白结尾」来排除「$100 与 $200」这类货币文本。
          if (src[0] === "$" && !/[\s$]/.test(src[1] || "")) {
            const end = findMathEnd(src, 1, "$");
            if (end > 1) {
              const content = src.slice(1, end);
              if (!/\s$/.test(content) && !/\d/.test(src[end + 1] || "")) {
                return token("mathInline", src.slice(0, end + 1), content, false);
              }
            }
          }

          return undefined;
        };

        return [
          {
            name: "mathBlock",
            level: "block",
            start: blockStart,
            tokenizer: tokenizeBlockMath,
            renderer: token => placeholder(token.raw, token.text, true)
          },
          {
            name: "mathInline",
            level: "inline",
            start: inlineStart,
            tokenizer: tokenizeInlineMath,
            renderer: token => placeholder(token.raw, token.text, token.display)
          }
        ];
      }
