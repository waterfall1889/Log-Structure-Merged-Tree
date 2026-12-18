(function () {
  "use strict";

  const CONTENT_PATH = "./content.md";
  const markdownBody = document.getElementById("markdown-body");
  const tocNav = document.getElementById("toc-nav");
  const tocFilter = document.getElementById("toc-filter");
  const expandAllBtn = document.getElementById("toc-expand-all");
  const collapseAllBtn = document.getElementById("toc-collapse-all");
  const themeToggle = document.getElementById("theme-toggle");
  const menuToggle = document.getElementById("menu-toggle");
  const sidebar = document.getElementById("sidebar");
  const backdrop = document.getElementById("sidebar-backdrop");

  function setupThemeToggle() {
    themeToggle.addEventListener("click", function () {
      const current = document.documentElement.getAttribute("data-theme") || "light";
      const next = current === "dark" ? "light" : "dark";
      document.documentElement.setAttribute("data-theme", next);
      localStorage.setItem("lsm-demo-theme", next);
    });
  }

  function setSidebarOpen(open) {
    sidebar.classList.toggle("is-open", open);
    backdrop.hidden = !open;
    menuToggle.setAttribute("aria-expanded", String(open));
  }

  function setupMobileMenu() {
    menuToggle.addEventListener("click", function () {
      setSidebarOpen(!sidebar.classList.contains("is-open"));
    });
    backdrop.addEventListener("click", function () {
      setSidebarOpen(false);
    });
  }

  function makeSlug(text, usedIds) {
    const base =
      text
        .trim()
        .toLowerCase()
        .replace(/[^\p{L}\p{N}\s_-]+/gu, "")
        .replace(/\s+/g, "-") || "section";
    let candidate = base;
    let suffix = 2;
    while (usedIds.has(candidate)) {
      candidate = base + "-" + suffix;
      suffix += 1;
    }
    usedIds.add(candidate);
    return candidate;
  }

  function buildHeadingTree(headings) {
    const root = { level: 0, children: [] };
    const stack = [root];

    headings.forEach(function (node) {
      while (stack.length > 1 && stack[stack.length - 1].level >= node.level) {
        stack.pop();
      }
      stack[stack.length - 1].children.push(node);
      stack.push(node);
    });

    return root.children;
  }

  function createChevronIcon() {
    const svg = document.createElementNS("http://www.w3.org/2000/svg", "svg");
    svg.setAttribute("viewBox", "0 0 16 16");
    svg.setAttribute("width", "12");
    svg.setAttribute("height", "12");
    svg.setAttribute("fill", "none");
    svg.setAttribute("stroke", "currentColor");
    svg.setAttribute("stroke-width", "1.8");
    svg.setAttribute("stroke-linecap", "round");
    svg.setAttribute("stroke-linejoin", "round");

    const path = document.createElementNS("http://www.w3.org/2000/svg", "path");
    path.setAttribute("d", "M4 6l4 4 4-4");
    svg.appendChild(path);
    return svg;
  }

  function renderTocList(nodes, depth) {
    const ul = document.createElement("ul");
    ul.className = "toc-list toc-level-" + depth;

    nodes.forEach(function (node) {
      const li = document.createElement("li");
      li.className = "toc-item level-" + node.level;
      li.dataset.targetId = node.id;

      const row = document.createElement("div");
      row.className = "toc-row";

      if (node.children.length > 0) {
        const toggleBtn = document.createElement("button");
        toggleBtn.type = "button";
        toggleBtn.className = "toc-toggle";
        toggleBtn.setAttribute("aria-label", "折叠或展开子目录");
        toggleBtn.appendChild(createChevronIcon());
        toggleBtn.addEventListener("click", function () {
          li.classList.toggle("is-collapsed");
        });
        row.appendChild(toggleBtn);
      } else {
        const spacer = document.createElement("span");
        spacer.className = "toc-spacer";
        row.appendChild(spacer);
      }

      const link = document.createElement("a");
      link.className = "toc-link";
      link.href = "#" + encodeURIComponent(node.id);
      link.textContent = node.text;
      link.title = node.text;
      link.addEventListener("click", function () {
        if (window.innerWidth <= 900) {
          setSidebarOpen(false);
        }
      });
      row.appendChild(link);
      li.appendChild(row);

      if (node.children.length > 0) {
        li.appendChild(renderTocList(node.children, Math.min(depth + 1, 4)));
      }

      ul.appendChild(li);
    });

    return ul;
  }

  function setupToc(container) {
    const headingEls = Array.from(container.querySelectorAll("h1, h2, h3, h4"));
    const usedIds = new Set();

    const flatHeadings = headingEls.map(function (el) {
      const level = Number(el.tagName.slice(1));
      const text = el.textContent.trim();
      const id = makeSlug(text, usedIds);
      el.id = id;

      const anchor = document.createElement("a");
      anchor.className = "heading-anchor";
      anchor.href = "#" + encodeURIComponent(id);
      anchor.setAttribute("aria-label", "定位到 " + text);
      anchor.textContent = "#";
      el.appendChild(anchor);

      return { id: id, text: text, level: level, element: el, children: [] };
    });

    tocNav.innerHTML = "";
    if (flatHeadings.length === 0) {
      const empty = document.createElement("div");
      empty.className = "toc-empty";
      empty.textContent = "暂无目录（请在 content.md 中使用 # / ## / ### / #### 标题）";
      tocNav.appendChild(empty);
      return;
    }

    const tree = buildHeadingTree(flatHeadings);
    tocNav.appendChild(renderTocList(tree, 1));

    const itemById = new Map();
    tocNav.querySelectorAll(".toc-item").forEach(function (li) {
      itemById.set(li.dataset.targetId, li);
    });

    function setActive(id) {
      tocNav.querySelectorAll(".toc-row.is-active").forEach(function (row) {
        row.classList.remove("is-active");
      });
      const activeItem = itemById.get(id);
      if (!activeItem) {
        return;
      }
      const row = activeItem.querySelector(":scope > .toc-row");
      if (row) {
        row.classList.add("is-active");
      }
      let parent = activeItem.parentElement ? activeItem.parentElement.closest(".toc-item") : null;
      while (parent) {
        parent.classList.remove("is-collapsed");
        parent = parent.parentElement ? parent.parentElement.closest(".toc-item") : null;
      }
    }

    function updateActiveByScroll() {
      const offset = 96;
      let current = flatHeadings[0];
      for (let i = 0; i < flatHeadings.length; i += 1) {
        const rect = flatHeadings[i].element.getBoundingClientRect();
        if (rect.top <= offset) {
          current = flatHeadings[i];
        } else {
          break;
        }
      }
      if (current) {
        setActive(current.id);
      }
    }

    let ticking = false;
    window.addEventListener(
      "scroll",
      function () {
        if (!ticking) {
          window.requestAnimationFrame(function () {
            updateActiveByScroll();
            ticking = false;
          });
          ticking = true;
        }
      },
      { passive: true }
    );
    updateActiveByScroll();

    expandAllBtn.addEventListener("click", function () {
      tocNav.querySelectorAll(".toc-item.is-collapsed").forEach(function (li) {
        li.classList.remove("is-collapsed");
      });
    });

    collapseAllBtn.addEventListener("click", function () {
      tocNav.querySelectorAll(".toc-item").forEach(function (li) {
        if (li.querySelector(":scope > .toc-list")) {
          li.classList.add("is-collapsed");
        }
      });
    });

    tocFilter.addEventListener("input", function () {
      const query = tocFilter.value.trim().toLowerCase();
      const allItems = Array.from(tocNav.querySelectorAll(".toc-item"));
      if (!query) {
        allItems.forEach(function (li) {
          li.classList.remove("is-hidden");
        });
        return;
      }
      allItems.forEach(function (li) {
        li.classList.add("is-hidden");
      });
      allItems.forEach(function (li) {
        const link = li.querySelector(":scope > .toc-row > .toc-link");
        if (link && link.textContent.toLowerCase().includes(query)) {
          li.classList.remove("is-hidden");
          let parent = li.parentElement ? li.parentElement.closest(".toc-item") : null;
          while (parent) {
            parent.classList.remove("is-hidden");
            parent.classList.remove("is-collapsed");
            parent = parent.parentElement ? parent.parentElement.closest(".toc-item") : null;
          }
        }
      });
    });
  }

  function enhanceCodeBlocks(container) {
    container.querySelectorAll("pre > code").forEach(function (codeEl) {
      const pre = codeEl.parentElement;
      if (codeEl.classList.contains("language-mermaid")) {
        return;
      }
      if (window.hljs) {
        window.hljs.highlightElement(codeEl);
      }

      const wrapper = document.createElement("div");
      wrapper.className = "code-block-wrap";
      pre.parentNode.insertBefore(wrapper, pre);
      wrapper.appendChild(pre);

      const copyBtn = document.createElement("button");
      copyBtn.type = "button";
      copyBtn.className = "code-copy-btn";
      copyBtn.textContent = "复制";
      copyBtn.addEventListener("click", function () {
        if (!navigator.clipboard) {
          return;
        }
        navigator.clipboard.writeText(codeEl.textContent || "").then(function () {
          copyBtn.textContent = "已复制";
          window.setTimeout(function () {
            copyBtn.textContent = "复制";
          }, 1500);
        });
      });
      wrapper.appendChild(copyBtn);
    });
  }

  function renderMermaidIfNeeded(container) {
    const blocks = container.querySelectorAll("pre > code.language-mermaid");
    if (blocks.length === 0) {
      return;
    }
    const script = document.createElement("script");
    script.src = "https://cdn.jsdelivr.net/npm/mermaid@11/dist/mermaid.min.js";
    script.onload = function () {
      if (!window.mermaid) {
        return;
      }
      blocks.forEach(function (codeEl) {
        const pre = codeEl.parentElement;
        const div = document.createElement("div");
        div.className = "mermaid";
        div.textContent = codeEl.textContent;
        pre.replaceWith(div);
      });
      const isDark = document.documentElement.getAttribute("data-theme") === "dark";
      window.mermaid.initialize({ startOnLoad: false, theme: isDark ? "dark" : "default" });
      window.mermaid.run();
    };
    document.head.appendChild(script);
  }

  function showLoadError(err) {
    markdownBody.innerHTML =
      '<div class="error-card">' +
      "<h2>无法加载 content.md</h2>" +
      "<p>如果当前是通过 <code>file://</code> 双击打开的，浏览器会拦截本地文件读取。</p>" +
      "<p>请在仓库根目录运行以下命令预览，或通过 GitHub Pages 访问：</p>" +
      "<pre><code>python3 -m http.server -d demo 8000</code></pre>" +
      "<p style=\"font-size:13px;color:var(--text-muted);\">错误详情：" +
      String(err && err.message ? err.message : err) +
      "</p>" +
      "</div>";
  }

  async function init() {
    setupThemeToggle();
    setupMobileMenu();

    try {
      const response = await fetch(CONTENT_PATH, { cache: "no-cache" });
      if (!response.ok) {
        throw new Error("HTTP " + response.status);
      }
      const md = await response.text();
      if (window.marked) {
        window.marked.setOptions({ gfm: true, breaks: false });
        markdownBody.innerHTML = window.marked.parse(md);
      } else {
        markdownBody.textContent = md;
      }
      setupToc(markdownBody);
      enhanceCodeBlocks(markdownBody);
      renderMermaidIfNeeded(markdownBody);
    } catch (err) {
      showLoadError(err);
    }
  }

  init();
})();
