# 32blit-sdk: rules every agent and subagent must follow

- **Reuse before you write.** Look up the shared control or helper in `docs/runbooks/editor-building-blocks.md` or `docs/runbooks/sdk-modules.md`. Use it, or extend it for every caller. Never copy it.
- **Edit, don't rewrite.** Change only the lines you mean to change. Never replace a whole existing file, and keep its line endings.
- **One commit, one undo step.** Editor values commit through the document's history; there is no staged Apply.
- **Student code** (`examples/`, `templates/`, docs snippets): named functions, no lambdas. No trailing comments anywhere.
- **Public declarations** get a `/// @brief` comment above them. Every behaviour change gets a focused test that would fail without it.
- **No workstation paths, IPs, hostnames, credentials or ROM-derived names** in tracked files.
- **Before saying done:**
  - run `python tools/agent_check.py <files you changed>`, fix its errors, and run the tests it lists;
  - check the result in the program you just built;
  - report what you didn't verify.
- **Commit only your own hunks,** then run `python tools/agent_check.py --commit HEAD`.
