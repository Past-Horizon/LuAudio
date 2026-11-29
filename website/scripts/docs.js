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

entries.forEach(([fileName, documentInfo], index) => {
    const sourcePath = documentInfo.path;
    const button = document.createElement("button");
    button.type = "button";
    button.append(document.createTextNode(fileName.replace(/\.md$/i, "")));

    // difficulty marker signals how hard it is to learn said documentation (1 is easy and 5 is hard)
    const marker = document.createElement("span");
    marker.className = "difficulty-marker";
    marker.textContent = `${documentInfo.difficulty}/5`;
    marker.setAttribute("aria-label", `Difficulty ${documentInfo.difficulty} out of 5`);
    button.append(marker);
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
