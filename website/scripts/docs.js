import DOMPurify from "dompurify";
import hljs from "highlight.js/lib/core";
import cpp from "highlight.js/lib/languages/cpp";
import "highlight.js/styles/github-dark.css";
import { marked } from "marked";
import documentMap from "../data/docs.json";

hljs.registerLanguage("cpp", cpp);
marked.use({
    renderer: {
        code({ text, lang }) {
            if (!lang || !hljs.getLanguage(lang.toLowerCase())) {
                return false;
            }

            const highlighted = hljs.highlight(text, { language: "cpp" }).value;
            return `<pre><code class="hljs language-cpp">${highlighted}</code></pre>`;
        },
    },
});

const content = document.querySelector("#markdown-body");
const sidebar = document.querySelector("#sidebar-content");
const sidebarPanel = document.querySelector(".sidebar");
const actionsTrigger = document.querySelector("#doc-actions-trigger");
const actionsPanel = document.querySelector("#doc-actions-panel");
const copyButton = document.querySelector("#copy-markdown");
const downloadButton = document.querySelector("#download-markdown");
let currentMarkdown = "";
let currentFileName = "";
const mobileSidebarQuery = window.matchMedia("(max-width: 900px) and (hover: none) and (pointer: coarse)");
const SidebarState = Object.freeze({ OPEN: "open", CLOSED: "closed" });
let sidebarState = SidebarState.OPEN;
let swipeStart = null;
const markdownSources = import.meta.glob("../../docs/**/*.md", {
    eager: true,
    import: "default",
    query: "?raw",
});

const renderDocument = async (fileName, sourcePath) => {
    const markdown = markdownSources[sourcePath];

    if (typeof markdown !== "string") {
        currentMarkdown = "";
        currentFileName = "";
        downloadButton.disabled = true;
        content.textContent = `${fileName} is listed, but its Markdown file is not available.`;
        return;
    }

    currentMarkdown = markdown;
    currentFileName = fileName;
    downloadButton.disabled = false;
    content.innerHTML = DOMPurify.sanitize(await marked.parse(markdown));
};

const setActionsOpen = (isOpen) => {
    actionsPanel.hidden = !isOpen;
    actionsTrigger.setAttribute("aria-expanded", String(isOpen));
};

actionsTrigger.addEventListener("click", () => {
    setActionsOpen(actionsPanel.hidden);
});

document.addEventListener("click", (event) => {
    const target = event.target;
    if (!(target instanceof Node)
        || actionsPanel.hidden
        || actionsPanel.contains(target)
        || actionsTrigger.contains(target)) {
        return;
    }

    setActionsOpen(false);
});

copyButton.addEventListener("click", async () => {
    await navigator.clipboard.writeText(currentMarkdown);
});

downloadButton.addEventListener("click", () => {
    const url = URL.createObjectURL(new Blob([currentMarkdown], { type: "text/markdown;charset=utf-8" }));
    const link = document.createElement("a");
    link.href = url;
    link.download = currentFileName;
    document.body.append(link);
    link.click();
    link.remove();
    window.setTimeout(() => URL.revokeObjectURL(url), 1000);
});

const setSidebarState = (state) => {
    sidebarState = state;
    const isClosed = state === SidebarState.CLOSED;
    document.body.classList.toggle("sidebar-closed", isClosed);
    sidebarPanel.setAttribute("aria-hidden", String(isClosed));
    sidebarPanel.inert = isClosed;
};

mobileSidebarQuery.addEventListener("change", () => {
    setSidebarState(SidebarState.OPEN);
});

document.addEventListener("touchstart", (event) => {
    if (!mobileSidebarQuery.matches || event.touches.length !== 1) {
        swipeStart = null;
        return;
    }

    const touch = event.touches[0];
    swipeStart = { x: touch.clientX, y: touch.clientY };
}, { passive: true });

document.addEventListener("touchend", (event) => {
    if (!mobileSidebarQuery.matches || !swipeStart) {
        return;
    }

    const touch = event.changedTouches[0];
    const deltaX = touch.clientX - swipeStart.x;
    const deltaY = touch.clientY - swipeStart.y;

    if (Math.abs(deltaX) >= 60 && Math.abs(deltaX) > Math.abs(deltaY)) {
        if (deltaX < 0 && sidebarState === SidebarState.OPEN) {
            setSidebarState(SidebarState.CLOSED);
        } else if (deltaX > 0 && sidebarState === SidebarState.CLOSED) {
            setSidebarState(SidebarState.OPEN);
        }
    }

    swipeStart = null;
}, { passive: true });

document.addEventListener("touchcancel", () => {
    swipeStart = null;
}, { passive: true });

const entries = Object.entries(documentMap);

entries.forEach(([fileName, documentInfo], index) => {
    const sourcePath = documentInfo.path;
    const button = document.createElement("button");
    button.type = "button";
    button.className = "docs-button";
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
        setActionsOpen(false);
        await renderDocument(fileName, sourcePath);
    });

    sidebar.append(button);

    if (index === 0) {
        button.classList.add("active");
        button.setAttribute("aria-current", "page");
        renderDocument(fileName, sourcePath);
    }
});
