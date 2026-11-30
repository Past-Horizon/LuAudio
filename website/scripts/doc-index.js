import docIndex from "../data/DocIndex.json";

const drawerList = document.querySelector("#index-drawers");
const searchInput = document.querySelector("#index-search");
const searchStatus = document.querySelector("#index-search-status");
const kindFilter = document.querySelector("#index-kind-filter");
const kindFilterOptions = document.querySelector("#index-kind-filter-options");
const kindFilterCount = document.querySelector("#index-kind-filter-count");
const entriesBySource = new Map();
const disclosureGroups = [];

const appendTextField = (parent, label, value) => {
    if (!value) {
        return;
    }

    const heading = document.createElement("h4");
    const text = document.createElement("p");
    heading.textContent = label;
    text.textContent = value;
    parent.append(heading, text);
};

const appendListField = (parent, label, values, createValue) => {
    if (!values.length) {
        return;
    }

    const heading = document.createElement("h4");
    const list = document.createElement("ul");
    heading.textContent = label;
    values.forEach((value) => {
        const item = document.createElement("li");
        createValue(item, value);
        list.append(item);
    });
    parent.append(heading, list);
};

const createSubDrawer = (entry) => {
    const drawer = document.createElement("details");
    const title = document.createElement("summary");
    const name = document.createElement("code");
    const panel = document.createElement("div");

    drawer.className = "index-sub-drawer";
    name.textContent = entry.name;
    title.append(name, ` (${entry.kind})`);
    panel.className = "index-sub-drawer-panel";
    
    if (entry.code) {
        const pre = document.createElement("pre");
        const code = document.createElement("code");
        code.textContent = entry.code;
        pre.append(code);
        panel.append(pre);
    }

    appendTextField(panel, "Summary", entry.summary);
    appendTextField(panel, "Details", entry.details);
    appendListField(panel, "Parameters", entry.params, (item, parameter) => {
        const parameterName = document.createElement("code");
        parameterName.textContent = parameter.name;
        item.append(parameterName, ` — ${parameter.text}`);
    });
    appendTextField(panel, "Returns", entry.returns);

    if (entry.example) {
        const heading = document.createElement("h4");
        const pre = document.createElement("pre");
        const code = document.createElement("code");
        heading.textContent = "Example";
        code.textContent = entry.example;
        pre.append(code);
        panel.append(heading, pre);
    }

    appendListField(panel, "Related", entry.related, (item, related) => {
        item.textContent = related;
    });

    drawer.append(title, panel);
    return drawer;
};

const getSearchableText = (entry) => [
    entry.name,
    entry.kind,
    entry.source,
    entry.code,
    entry.summary,
    entry.details,
    entry.returns,
    entry.example,
    ...entry.params.flatMap(({ name, text }) => [name, text]),
    ...entry.related,
].filter(Boolean).join(" ").normalize("NFKC").toLowerCase();

const createParentDrawer = ([source, entries]) => {
    const drawer = document.createElement("details");
    const title = document.createElement("summary");
    const content = document.createElement("div");

    drawer.className = "index-parent-drawer";
    title.textContent = `${docIndex.sourceRoot}/${source}`;
    content.className = "index-parent-content";
    const subDrawers = entries.map((entry) => ({
        entry,
        drawer: createSubDrawer(entry),
        searchText: getSearchableText(entry),
    }));
    content.append(...subDrawers.map(({ drawer: subDrawer }) => subDrawer));
    drawer.append(title, content);
    return { drawer, subDrawers };
};

docIndex.entries.forEach((entry) => {
    const sourceEntries = entriesBySource.get(entry.source) ?? [];
    sourceEntries.push(entry);
    entriesBySource.set(entry.source, sourceEntries);
});

disclosureGroups.push(...[...entriesBySource].map(createParentDrawer));
drawerList.append(...disclosureGroups.map(({ drawer }) => drawer));

let originalDisclosureState = null;

const updateSearchResults = () => {
    const terms = searchInput.value.trim().normalize("NFKC").toLowerCase().split(/\s+/).filter(Boolean);
    const selectedKinds = new Set(
        [...kindFilterOptions.querySelectorAll('input[type="checkbox"]:checked')].map(({ value }) => value),
    );
    const isFiltering = terms.length > 0 || selectedKinds.size > 0;

    kindFilterCount.textContent = selectedKinds.size > 0 ? ` (${selectedKinds.size})` : "";

    if (isFiltering && originalDisclosureState === null) {
        originalDisclosureState = new Map(
            [...drawerList.querySelectorAll("details")].map((drawer) => [drawer, drawer.open]),
        );
    }

    let matchingCount = 0;
    disclosureGroups.forEach(({ drawer, subDrawers }) => {
        let groupMatchCount = 0;
        subDrawers.forEach((subDrawer) => {
            const matchesSearch = terms.every((term) => subDrawer.searchText.includes(term));
            const matchesKind = selectedKinds.size === 0
                || selectedKinds.has(subDrawer.entry.kind)
                || (selectedKinds.has("internal") && subDrawer.entry.isInternal);
            const matches = matchesSearch && matchesKind;
            subDrawer.drawer.hidden = !matches;
            if (matches) {
                matchingCount += 1;
                groupMatchCount += 1;
            }
            if (isFiltering && matches) {
                subDrawer.drawer.open = true;
            }
        });

        drawer.hidden = groupMatchCount === 0;
        if (isFiltering && groupMatchCount > 0) {
            drawer.open = true;
        }
    });

    if (isFiltering) {
        searchStatus.hidden = false;
        searchStatus.textContent = matchingCount === 0 ? "No results" : `${matchingCount} results`;
        return;
    }

    if (originalDisclosureState !== null) {
        originalDisclosureState.forEach((wasOpen, drawer) => {
            drawer.open = wasOpen;
        });
        originalDisclosureState = null;
    }
    searchStatus.hidden = true;
    searchStatus.textContent = "";
};

searchInput.addEventListener("input", updateSearchResults);
kindFilterOptions.addEventListener("change", updateSearchResults);
document.addEventListener("click", (event) => {
    if (!kindFilter.contains(event.target)) {
        kindFilter.open = false;
    }
});
kindFilter.addEventListener("keydown", (event) => {
    if (event.key === "Escape" && kindFilter.open) {
        kindFilter.open = false;
        kindFilter.querySelector("summary").focus();
    }
});
updateSearchResults();
