import DOMPurify from "dompurify";
import { marked } from "marked";
import documentMap from "../data/docs.json";

const content = document.querySelector("#markdown-content");
const sidebar = document.querySelector("#sidebar-content");
const markdownSources = import.meta.glob("../../docs/**/*.md", {
    eager: true,
    import: "default",
    query: "?raw",
});

for (const [fileName, sourcePath] of Object.entries(documentMap)) {
    const button = document.createElement("button");
    button.type = "button";
    button.textContent = fileName.replace(/\.md$/i, "");
    button.addEventListener("click", async () => {
        const markdown = markdownSources[sourcePath];

        if (typeof markdown !== "string") {
            content.textContent = `${fileName} is listed, but its Markdown file is not available.`;
            return;
        }

        content.innerHTML = DOMPurify.sanitize(await marked.parse(markdown));
    });

    sidebar.append(button);
}
