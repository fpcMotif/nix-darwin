---
name: surge
description: "Operate, inspect, benchmark, and mutate macOS Surge runtime and policies via surge-cli."
disable-model-invocation: true
---

# Surge CLI Ops

## Startup

1. Executable order: `surge-cli` in `PATH`, else `/Applications/Surge.app/Contents/Applications/surge-cli`.
2. Pass `--raw` for machine-readable JSON.
3. For remote instances, pass `--remote password@host:port`.

## Baseline & verification

Capture baseline before mutating, then re-read changed state after:

```bash
surge-cli --raw environment
surge-cli --raw dump policy
surge-cli --raw dump profile
```

## Mutations (`set`)

Use minimal key-path deltas, batch related keys in one call, treat `<nil>` and `(null)` as null, and re-check `environment` immediately:

```bash
surge-cli --raw set ProxyMode=2
surge-cli --raw set ProxyGroupSelection.Proxy=HK
surge-cli --raw set AutoPolicyGroupOverride.Streaming=<nil>
```

## Streaming commands

Read incremental chunks until `hasMore=false` or the command completion payload. Never assume a single response frame.

## Tailscale & WireGuard diagnostics

Use `proxy-runtime-status` before searching logs:

1. Run `surge-cli dump policy` to find the proxy `lineHash`.
2. Run `surge-cli --raw proxy-runtime-status <line-hash>`.
3. Inspect the `tailscale` or `wireguard` payload (WireGuard peer handshakes and underlying policy, or Tailscale session, Exit Node, DERP, and peer paths).

## Encryption benchmark

`surge-cli --raw benchmark encryption [data-size-mib]` (default 100 MiB, range 1 to 1024 MiB, streaming) measures local crypto throughput, unlike `test-policy-bandwidth` which measures proxy networks. With `--remote`, it benchmarks the remote Surge device.

## Platform notes & reference

Some device-management and profile-edit commands are platform-limited, so validate capability before automating.

Full command catalog, semantics, and environment keys: [Command Reference](references/command-reference.md).
