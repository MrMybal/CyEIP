---
id: cli
title: Command-line reference
description: Shared client and host flags, demo commands and relay options.
section: Deployment
order: 10
revision: 2
parent: network
kind: guide
previous: services
next: api
---

## Shared application options {#shared}

Applications using `cyeip::cli::parse()` retain unrecognized arguments for their own commands. `--help-cyeip` requests the shared help text. The example application also accepts `--help` and `-h`.

| Option | Purpose |
| --- | --- |
| `--cyeip-config file` | Load JSON peers, services and routes through installed factories |
| `--token token` | Host access token; otherwise use `CYEIP_TOKEN` |
| `--fingerprint sha256:...` | Pin the outgoing host, waiting client or relay certificate as appropriate |
| `--ca-file pem` | Additional trusted certificate authorities |
| `--verbose` | Include intermediate connection reports |

## Client {#client}

Choose exactly one connection mode when configuring a peer through flags.

| Option | Purpose |
| --- | --- |
| `--remote url` | Dial a direct host or tunnel |
| `--relay url --room id` | Join the host's room on a relay |
| `--wait-host address` | Listen for a reverse connection |
| `--peer-name name` | Provider suffix; default `remote` |

These options create a peer route with local fallback. `--remote` and `--wait-host` cannot be used with `--serve`.

## Host {#host}

| Option | Purpose |
| --- | --- |
| `--serve` | Run a host until interrupted |
| `--listen address` | Listen; default `127.0.0.1:7777` |
| `--no-listen` | Disable listening when dialing a client or joining a relay |
| `--connect-to url` | Dial a waiting reverse client |
| `--relay url` | Register a relay room |
| `--room id` | Select a room; otherwise generate one |
| `--relay-key key` | Registration key required by the relay |
| `--no-tls` | Disable listening TLS, normally for loopback behind a tunnel |
| `--insecure` | Permit cleartext listening on a non-loopback address |
| `--tls-cert pem --tls-key pem` | Use a certificate and its private key |
| `--cert-dir directory` | Store the generated self-signed certificate here |
| `--expose a,b` | Restrict eligible capability names |
| `--machine key=value` | Add advertised machine metadata; may be repeated |

The TLS certificate flags also configure a waiting client's certificate. C++ APIs expose additional timeout and quota settings that are not individual CLI flags.

## Demo commands {#demo}

| Command | Behavior |
| --- | --- |
| `generate prompt [words]` | Stream deterministic words; default 12, range 1–100000 |
| `wordcount file` | Count words and newline characters, return a report resource |
| `where` | Return the local machine description; never remote |
| `status` | Show routes and providers after a short connection opportunity |
| `chat message --service url --model name [--api-key-env VAR]` | Call a configured text chat service |

`wordcount` counts newline characters rather than adding an implicit final line for a file without a trailing newline. Demo output may include machine information; review it before sharing.

## Relay executable {#relay}

`cyeip-relay` accepts `--listen` (default `0.0.0.0:8443`), `--key`, `--tls-cert`, `--tls-key`, `--cert-dir` (default `./cyeip-relay-tls`), `--no-tls`, `--max-rooms` (256), `--max-sessions` (16 per room), `--version` and `--help`. This executable has its own option parser; `CYEIP_TOKEN` is not its registration key.
