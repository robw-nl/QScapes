# -----------------------------------------------------------------------------
# CBT Ledger Tracking Module
# -----------------------------------------------------------------------------
CBT_EXCLUDES = --exclude='.source*' --exclude='*.o' --exclude='*.d' --exclude='resources.c' --exclude='$(TARGET)*' --exclude='*.tmp' --exclude='*.log' --exclude='makefile' --exclude='ledger.mk' --exclude='compile_flags.txt' --exclude='.cbt_task'

snapshot_prep:
	@mkdir -p .source .source_cache
	@TMP_DIFF="/tmp/$(TARGET)_pending.diff"; \
	if [ -z "$$(ls -A .source_cache 2>/dev/null)" ]; then \
		echo "--- Initializing source cache (skipping initial diff) ---"; \
		rsync -a --delete $(CBT_EXCLUDES) ./ .source_cache/; \
		rm -f "$$TMP_DIFF"; \
	else \
		diff -U 5 -p -rN $(CBT_EXCLUDES) .source_cache/ ./ > "$$TMP_DIFF" || true; \
	fi

commit_ledger:
	@LEDGER=".source/daily_ledger.md"; \
	TMP_DIFF="/tmp/$(TARGET)_pending.diff"; \
	if [ -s "$$TMP_DIFF" ]; then \
		echo "--- Code changes verified. Committing to $$LEDGER ---"; \
		TX_ID="CBT-$$(date +%Y%m%d-%H%M%S)"; \
		TASK_VAL=""; \
		if [ -f .cbt_task ]; then TASK_VAL="$$(cat .cbt_task | xargs)"; fi; \
		awk -v tx_id="$$TX_ID" -v task="$$TASK_VAL" -f .source/commit_ledger.awk "$$TMP_DIFF" >> "$$LEDGER"; \
		rm -f "$$TMP_DIFF"; \
		rsync -a --delete $(CBT_EXCLUDES) ./ .source_cache/; \
	fi

.PHONY: snapshot_prep commit_ledger
