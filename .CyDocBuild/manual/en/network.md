---
id: network
title: Connect a remote host
description: Choose direct, tunnel, reverse or relay connections and configure authentication.
section: Deployment
order: 8
revision: 2
kind: guide
previous: engine-integration
next: services
---

## Choose the connection direction {#modes}

Run the same application and compatible capability contracts on both machines. The host exposes registered local implementations; the client selects `peer:<name>`. CyEIP does not upload executable code or install the application's engines on the host.

| Mode | Listening endpoint | Choose it when |
| --- | --- | --- |
| Direct | Host | The client can reach an open host port |
| Tunnel | External tunnel forwards to host loopback | The host cannot accept inbound traffic directly |
| Reverse | Client; the host dials out | The client has a reachable listening address |
| Relay | Separate `cyeip-relay` | Neither application can accept inbound traffic |

The following commands use `cyeip-demo` on your PATH. Environment values such as `HOST_FINGERPRINT` must contain the actual values displayed by the relevant endpoint.

## First connection on loopback {#loopback}

**Goal:** verify peer execution on one machine before configuring TLS or a public endpoint. Prerequisite: the [built demo](doc:quickstart#demo), available in both terminals.

Open two terminals. In the first:

```sh
cyeip-demo --serve --listen 127.0.0.1:7777 --no-tls
```

The host prints a generated access token. In the second, put that value in `CYEIP_TOKEN`, then run:

```sh
cyeip-demo --remote ws://127.0.0.1:7777 generate "hello" 12
```

Set an environment value with `$env:CYEIP_TOKEN = 'value'` in PowerShell or `export CYEIP_TOKEN='value'` in a POSIX shell. Use the generated token, not the literal word `value`. Stop the host with Ctrl+C.

**Expected result:** the client streams words and its summary identifies `peer:remote`. If it says `local`, check the token, running host, URL and route before proceeding. `--no-tls` is used here only for loopback; use the TLS instructions below for another machine.

## Direct TLS {#direct}

On the host:

```sh
cyeip-demo --serve --listen 0.0.0.0:7777
```

Allow the chosen port in your deployment's firewall. TLS is enabled by default. On the client, set `CYEIP_TOKEN` and `HOST_FINGERPRINT` from the host's output, then:

```powershell
cyeip-demo --remote wss://host.example.com:7777 --fingerprint $env:HOST_FINGERPRINT generate "hello"
```

```sh
cyeip-demo --remote wss://host.example.com:7777 --fingerprint "$HOST_FINGERPRINT" generate "hello"
```

Replace the illustrative hostname. Default self-signed certificates are retained in a per-user, per-application configuration directory, keeping their fingerprints stable. Supply `--tls-cert` and `--tls-key` to use your own certificate. A publicly trusted certificate uses normal verification; `--ca-file` adds a trusted CA bundle.

## TLS tunnel {#tunnel}

Keep the host on loopback with `--no-tls` as in the first example. Configure your tunnel to forward its public HTTPS endpoint to `http://127.0.0.1:7777`, including WebSocket upgrades. Pass that HTTPS endpoint to the client with `--remote`. CyEIP accepts HTTP/HTTPS addresses and maps them to WebSocket transport. The client still needs the host token.

A tunnel is separate software you install and operate. CyEIP neither creates the tunnel nor removes a notebook provider's session and resource limits. For a notebook, build the same application there, then expose its loopback host. Keep access tokens in the notebook's secret/environment mechanism.

## Reverse connection {#reverse}

On the calling machine, set `CYEIP_TOKEN` to the token shared with the host, then start:

```sh
cyeip-demo --wait-host 0.0.0.0:7777 generate "hello"
```

This waiting client presents a TLS certificate. Give its displayed fingerprint to the host. On the remote machine, set the same `CYEIP_TOKEN` and `CLIENT_FINGERPRINT`, then:

```sh
cyeip-demo --serve --no-listen --connect-to wss://client.example.com:7777 --fingerprint "$CLIENT_FINGERPRINT"
```

In PowerShell use `$env:CLIENT_FINGERPRINT`. The fingerprint to pin belongs to the waiting client. Its default certificate persists between runs. A new job waits up to `PeerOptions::connectWaitMs` (10 seconds by default) while a connection is in progress. If setup takes longer and the job falls back locally, run the client command again once the host is dialing, or configure a longer wait through the C++ options or peer JSON.

## Relay {#relay}

Run `cyeip-relay` on a machine reachable by both applications. It uses TLS by default. Set the private relay registration key and certificate fingerprints in your environment. In a POSIX shell:

```sh
cyeip-relay --listen 0.0.0.0:8443 --key "$RELAY_KEY"
cyeip-demo --serve --no-listen --relay wss://relay.example.com:8443 --relay-key "$RELAY_KEY" --fingerprint "$RELAY_FINGERPRINT"
```

These are separate long-running processes. In PowerShell replace environment expansions with `$env:RELAY_KEY` and `$env:RELAY_FINGERPRINT`. Give the client the host's printed room and token, then run:

```sh
cyeip-demo --relay wss://relay.example.com:8443 --room "$ROOM" --fingerprint "$RELAY_FINGERPRINT" generate "hello"
```

The host token comes from `CYEIP_TOKEN`; the relay registration key is distinct and is needed by hosts registering rooms. Sessions are encrypted end to end by default using X25519 and AES-256-GCM with token-bound keys. The relay still observes connection metadata, traffic size and timing. TLS protects each connection to the relay. If the relay has a public trusted certificate, its fingerprint flag is unnecessary.

## Exposure and disconnections {#security}

Use `--expose demo.generate,demo.wordcount` to restrict advertised capabilities. `localOnly` handlers are never exposed. By default, the host admits 8 clients, 16 jobs per client and retains disconnected sessions for 60 seconds to allow reconnection and replay. Resource and cache limits are configurable in `HostOptions`.

Session resumption is bounded by that grace period and the host remaining alive; it is not durable job persistence. After the window expires, consult the job error and decide what to retry. Avoid `--insecure` outside a controlled deployment: it permits cleartext listening beyond loopback.
