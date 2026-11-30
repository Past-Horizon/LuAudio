import { defineConfig } from "vite";
import { fileURLToPath } from "node:url";

const websiteDirectory = fileURLToPath(new URL(".", import.meta.url));

export default defineConfig({
    base: "./",
    build: {
        rollupOptions: {
            input: {
                home: `${websiteDirectory}/index.html`,
                docs: `${websiteDirectory}/docs.html`,
                docIndex: `${websiteDirectory}/doc-index.html`,
            },
        },
    },
});
