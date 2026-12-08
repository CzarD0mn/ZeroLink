PY ?= python3

.PHONY: test lint check demo

test:
	$(PY) -m unittest discover -s tests -t .

lint:
	@$(PY) -m pyflakes zerolink tests 2>/dev/null || echo "(pyflakes not installed, skipped)"
	@if command -v shellcheck >/dev/null; then \
	  (cd scripts && shellcheck -x *.sh lib/common.sh) && shellcheck install.sh; \
	else echo "(shellcheck not installed, skipped)"; fi

check: test lint

demo:
	$(PY) -m zerolink --demo
