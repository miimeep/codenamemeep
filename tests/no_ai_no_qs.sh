#!/bin/sh
# Module 25 guard: the daemon never starts Quickshell and has no AI service.
# Comments and the rice's own config keys (policies.ai) are allowed. The
# bundled scripts and Hyprland config (data/scripts, data/hypr) are checked
# too, since a fresh install runs them without the rice.
root=${1:?source root}
fail=0
# Spawning qs: "qs" as an argv element or a `qs ipc`/`qs -c`/`qs -p` command string.
if grep -rnE '\{ *"(qs|quickshell)"|"qs (ipc|-c|-p)' "$root/src" | grep -vE '^\S+:[0-9]+:\s*//'; then
    echo "qs invocation found"; fail=1
fi
if grep -rnE '(^|[^-#a-zA-Z_])qs +(ipc|-c|-p)' "$root/data/scripts" "$root/data/hypr" | grep -vE '^\S+:[0-9]+:\s*(--|#)'; then
    echo "qs invocation found in bundled scripts/config"; fail=1
fi
# AI backends and their endpoints.
if grep -rniE 'gemini|openai|ollama|anthropic|generativelanguage|mistral\.ai|/v1/chat' "$root/src" | grep -vE '^\S+:[0-9]+:\s*//'; then
    echo "AI code path found"; fail=1
fi
if grep -rniE 'gemini|openai|ollama|anthropic|generativelanguage|mistral\.ai|/v1/chat|/ai/' "$root/data/scripts" "$root/data/hypr" | grep -vE '^\S+:[0-9]+:\s*(--|#)'; then
    echo "AI code path found in bundled scripts/config"; fail=1
fi
# Nothing bundled may point back at the rice's Quickshell config.
if grep -rnE 'quickshell/ii|QUICKSHELL_CONFIG_NAME' "$root/data/scripts" "$root/data/hypr"; then
    echo "rice path found in bundled scripts/config"; fail=1
fi
exit $fail
