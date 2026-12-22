#!/bin/sh
# Module 25 guard: the daemon never starts Quickshell and has no AI service.
# Comments and the rice's own config keys (policies.ai) are allowed.
root=${1:?source root}
fail=0
# Spawning qs: "qs" as an argv element or a `qs ipc`/`qs -c`/`qs -p` command string.
if grep -rnE '\{ *"(qs|quickshell)"|"qs (ipc|-c|-p)' "$root/src" | grep -vE '^\S+:[0-9]+:\s*//'; then
    echo "qs invocation found"; fail=1
fi
# AI backends and their endpoints.
if grep -rniE 'gemini|openai|ollama|anthropic|generativelanguage|mistral\.ai|/v1/chat' "$root/src" | grep -vE '^\S+:[0-9]+:\s*//'; then
    echo "AI code path found"; fail=1
fi
exit $fail
