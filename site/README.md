# Sophicfire web page

A static page that introduces Sophicfire and links to its downloads and its GitHub repository. Its text follows `README.md` and `README.zh-CN.md` at the top of the repository; when they change, change the page too.

- `index.html`: English
- `zh.html`: 中文
- `style.css`, `img/`: the style sheet and the pictures (copies of `docs/tutorials/book/img/ai/` and of the app icon)

Every path is relative and nothing is loaded from another site, so the folder works wherever it is put. To publish it, upload the whole folder to a directory of the web host, for example `sophicfire/` under the site's root; the page is then at `/sophicfire/` and the Chinese one at `/sophicfire/zh.html`. The installers and the tutorial PDFs stay on GitHub Releases; the page only links to them.

Copyright (c) 2026 Wendong Wang. MPL-2.0.
