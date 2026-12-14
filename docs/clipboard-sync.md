# Clipboard sync

Text can be copied on one side of a stream and pasted on the other. Only text
is transferred; images and files are not supported by the host endpoint.

## Triggers

| Trigger | Direction | When |
|---|---|---|
| SDL clipboard update event | client → host | The local clipboard changed. |
| Stream window gains focus | client → host | Fallback for text copied before the stream started. |
| Stream window loses focus | host → client | The host clipboard is fetched so it is ready to paste locally. |
| `Ctrl+Alt+Shift+B` | client → host | Manual send (forces resend even if unchanged). |
| `Ctrl+Alt+Shift+G` | host → client | Manual fetch (forces local update even if unchanged). |

The key combos are only registered when the matching direction is enabled, so
they never swallow a combo that would do nothing. Empty or non-text local
clipboards are replaced cleanly when fetching text from the host. The existing
`Ctrl+Alt+Shift+V` (type the clipboard into the host) is unchanged.

## Setting & CLI

`Settings → Input → Clipboard sync`, stored as `clipboardsync` (CLI: `--clipboard-sync <off|send|receive|both>`):

| Value | Behaviour |
|---|---|
| Off | Nothing is sent or applied. |
| Send to host | The local clipboard reaches the host. |
| Receive from host | The host clipboard reaches the local clipboard. |
| Send and receive | Both directions. |

The requests run on a dedicated thread, so the stream is never stalled by
them; the local clipboard is only read and written on the streaming thread.

## Host requirements

The host must implement the GameStream clipboard endpoint:

```
GET  /actions/clipboard?type=text   -> host clipboard as text
POST /actions/clipboard?type=text   -> replaces the host clipboard
```

It is served on the paired-client HTTPS port and requires **all** of:

| Requirement | Consequence if missing |
|---|---|
| A client certificate that matches a paired client | The TLS handshake is rejected. |
| `Clipboard Read` / `Clipboard Write` for that client in the host's web UI | `401` — the host refuses. |
| The client owning an active stream | `403` — the host refuses. |

The first client paired with a host receives every permission; later clients
start with view and list only, so the clipboard permissions have to be granted
explicitly.

NVIDIA GeForce Experience hosts do not implement the endpoint and are skipped
by the client.

## Troubleshooting

| Symptom | Cause | Fix |
|---|---|---|
| Nothing happens | The setting is off, or the direction you need is not selected. | Check `Settings → Input → Clipboard sync`. |
| Log: *"Failed to get the host clipboard: The host denied clipboard access"* | `401` — the client lacks the clipboard permission. | Grant Clipboard Read/Write for that client in the host's web UI. |
| Log: *"The client is not connected to a stream on the host"* | `403` — no active stream for this client. | Sync while a stream is running. |
| Log: *"The host does not support this clipboard operation"* | `400` — a clipboard type other than `text` was requested. | Text only, for now. |

## Relationship with the in-band protocol

Upstream is also looking at clipboard sync over a new in-band packet
([moonlight-qt#2019](https://github.com/moonlight-stream/moonlight-qt/pull/2019),
[moonlight-common-c#155](https://github.com/moonlight-stream/moonlight-common-c/pull/155)).
That route needs a protocol change, a matching host implementation and a
release of the common library before it works with any published host.

This implementation uses the existing `/actions/clipboard` endpoint, so it
works with hosts that are already released and needs no protocol change.
