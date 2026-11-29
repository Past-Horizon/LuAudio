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

const renderDocument = async (fileName, sourcePath) => {
    const markdown = markdownSources[sourcePath];

    if (typeof markdown !== "string") {
        content.textContent = `${fileName} is listed, but its Markdown file is not available.`;
        return;
    }

    content.innerHTML = DOMPurify.sanitize(await marked.parse(markdown));
};

const entries = Object.entries(documentMap);

entries.forEach(([fileName, sourcePath], index) => {
    const button = document.createElement("button");
    button.type = "button";
    button.textContent = fileName.replace(/\.md$/i, "");
    button.addEventListener("click", async () => {
        sidebar.querySelectorAll("button").forEach((item) => {
            item.classList.remove("active");
            item.removeAttribute("aria-current");
        });
        button.classList.add("active");
        button.setAttribute("aria-current", "page");
        await renderDocument(fileName, sourcePath);
    });

    sidebar.append(button);

    if (index === 0) {
        button.classList.add("active");
        button.setAttribute("aria-current", "page");
        renderDocument(fileName, sourcePath);
    }
});
