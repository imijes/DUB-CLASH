# Upstream note: a firmware's own web pages on fm1-base's site

Not a patch: nothing in `base/` changes. DUB CLASH's site is made by `tools/make_site.py`, which runs fm1-base's
`base/tools/make_site.py` and then copies the firmware's own pages (`PAGES` in it: none since v2-slim removed the
dub-plate press) and, when base's site left it out, `fm1ports.js` beside them.

- Upstream PR (fm1-base): let `make_site.py` copy each folder listed in `fm1.toml` (for example
  `site_pages = ["dubplate"]`) from `APP_DIR/web/` to the site, as it already does for `web/words`, and put
  `fm1ports.js` at the site's top whenever a firmware page imports it.
- Remove when: that lands in the fm1-base this repo pins; then `tools/make_site.py` goes, and `fm1.toml` lists the
  page instead.
