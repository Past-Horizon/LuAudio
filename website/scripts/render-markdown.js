import DOMPurify from "dompurify";
import hljs from "highlight.js/lib/core";
import cpp from "highlight.js/lib/languages/cpp";
import "highlight.js/styles/github-dark.css";
import { marked } from "marked";

hljs.registerLanguage("cpp", cpp);
marked.use({
    renderer: {
        code({ text, lang }) {
            const language = lang?.toLowerCase();
            if (!language || !hljs.getLanguage(language)) {
                return false;
            }

            const highlighted = hljs.highlight(text, { language }).value;
            return `<pre class="code-block"><code class="hljs language-${language}">${highlighted}</code></pre>`;
        },
    },
});

export const renderMarkdown = async (markdown) =>
    DOMPurify.sanitize(await marked.parse(markdown));
