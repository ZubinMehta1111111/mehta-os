# Mehta OS Front-End Interface Contract (ABI v1.3)

## Transport

- **Channel:** Line-delimited commands over Serial COM1 (`0x3F8`, 115200 8N1), or the interactive shell via `abi <command> [args]`.
- **Framing:** NDJSON. Each ABI response is one JSON object terminated by `\n`.
- **Version:** Successful and error envelopes from the kernel use `"abi":"1.3"`.

The browser desktop does not speak serial directly. `frontend/server.py` sends `abi …` lines to the kernel and returns the parsed envelope over HTTP.

## Response envelopes

### Success

```json
{"ok":true,"abi":"1.3","cmd":"<command>","data":{}}
```

`data` may be an object or an array, depending on the command.

### Error

```json
{"ok":false,"abi":"1.3","cmd":"<command>","error":{"code":"<ERR_CODE>","message":"<detail>"}}
```

### Error codes

| Code | Meaning |
| --- | --- |
| `EINVAL` | Invalid arguments, unknown command, or invalid path (`..`, `.`, missing `/`, empty component) |
| `ENOENT` | File, directory, process, or model not found |
| `EEXIST` | File or directory already exists |
| `EISDIR` | File read/write attempted on a directory |
| `ENOTDIR` | Parent path is not a directory, or `ls` of a file |
| `ENOSPC` | VFS node table or process table is full |
| `ENOTEMPTY` | `rm` of a non-empty directory |
| `EFBIG` | File payload exceeds 1023 bytes |
| `ENOMEM` | Kernel allocation or response-buffer failure |
| `EPERM` | Kill of a protected system process (PID 1 or 2) |
| `EIO` | Disk I/O failure during a persistent write or sync |

The HTTP bridge may also return `EKERNEL` or `EINTERNAL` for transport and server failures. Those codes are produced by `frontend/server.py`, not by the kernel ABI.

## Commands

| Command | Description |
| --- | --- |
| `ping` | Liveness check. `data`: `pong`, `uptime_ms` |
| `status` | OS metadata, heap, process/VFS counts, capabilities, storage summary, AI summary |
| `mem` | Heap metrics |
| `ps` | Tasks: `pid`, `name`, `state`, `ticks`, `prio`, `protected` |
| `spawn <name> [prio]` | Create a kernel worker. Default priority 2. Priority range 0..99 |
| `kill <pid>` | Stop a non-protected task |
| `ls [path]` | Directory listing (defaults to `/`) |
| `stat <path>` | Node metadata |
| `cat <path>` | File content, JSON-escaped |
| `write <path> <text>` | Create or overwrite a file. Payloads may use `\n`, `\t`, `\r`, `\\`, `\"` |
| `mkdir <path>` | Create a directory |
| `rm <path>` | Remove a file or empty directory |
| `events` | Recent backend events (`seq`, `ts_ms`, `kind`, `detail`), ring of 16 |
| `storage` | Backend, persistence, capacity, MehtaFS generation, dirty flag, last error |
| `sync` | Flush a full MehtaFS snapshot, or a RAM no-op |
| `ai status` | Engine ready flag, arena use, job counters |
| `ai models` | The three built-in demonstration models |
| `ai run <model> <input>` | Synchronous inference |
| `ai bench` | In-kernel 16×16 int32 matmul timing for this run |

### `status` capabilities

ABI v1.3 advertises:

```json
["spawn","kill","write_unescape","cat_1024","storage","sync","ai"]
```

`status.data.storage` includes `backend`, `persistent`, and `dirty`. `status.data.ai` includes `models_loaded`, `jobs_completed`, `arena_used`, and `arena_total`.

### Persistence fields

`storage` reports:

- `backend`: `ata` or `ramfs`
- `persistent`, `writable`
- `nodes_used`, `nodes_max` (48), `bytes_used`, `max_file_bytes` (1023)
- `fs`: `mehtafs-v1` or `ramfs`
- `generation`, `dirty`, `last_sync_ms`, `sectors_total` (145 on disk, 0 on RAM), `last_error`

On RAM, `sync` returns `flushed: false`, `generation: 0`, `sectors_written: 0`. On ATA, a successful `sync` writes 145 sectors and increments `generation`.

### AI models

| Name | Kind | Input | `output` shape |
| --- | --- | --- | --- |
| `tiny-mlp-xor` | `mlp` | `0,1` / `1,0` / `1,1` / `0,0` | integer `0` or `1` |
| `tiny-linear-classifier` | `linear` | four comma-separated integers | `{"label","index","scores"}` |
| `tiny-bigram-lm` | `bigram-lm` | short text | JSON string completion |

Unknown model names return `ENOENT`. These models are tiny demonstrations with built-in weights.

## Desktop HTTP bridge

`frontend/server.py` listens on `http://127.0.0.1:8080` by default.

Kernel ABI errors are returned as HTTP 400 with the kernel envelope. Bridge validation errors are HTTP 400. Cross-origin POST from a non-localhost origin is HTTP 403. Kernel transport failures are HTTP 503.

### GET

| Path | Maps to |
| --- | --- |
| `/` | Desktop HTML |
| `/api/health` | Bridge liveness plus `abi ping` |
| `/api/ping` | `abi ping` |
| `/api/status` | `abi status` |
| `/api/mem` | `abi mem` |
| `/api/ps` | `abi ps` |
| `/api/events` | `abi events` |
| `/api/storage` | `abi storage` |
| `/api/ai/status` | `abi ai status` |
| `/api/ai/models` | `abi ai models` |
| `/api/ls?path=` | `abi ls` |
| `/api/stat?path=` | `abi stat` |
| `/api/cat?path=` | `abi cat` |
| `/api/traffic` | Recorded serial TX/RX lines |
| `/api/bootlog` | Serial boot log from the current QEMU start |

### POST

JSON body, `Content-Type: application/json`.

| Path | Body | Maps to |
| --- | --- | --- |
| `/api/write` | `{path, content}` | `abi write` |
| `/api/mkdir` | `{path}` | `abi mkdir` |
| `/api/rm` | `{path}` | `abi rm` |
| `/api/sync` | `{}` | `abi sync` |
| `/api/ai/run` | `{model, input}` | `abi ai run` |
| `/api/ai/bench` | `{}` | `abi ai bench` |
| `/api/spawn` | `{name, prio?}` | `abi spawn` |
| `/api/kill` | `{pid}` | `abi kill` |
| `/api/abi` | `{cmd}` | `abi <cmd>` |
| `/api/shell` | `{cmd}` | raw shell command; `halt` is rejected |
| `/api/reboot` | `{}` | restart the QEMU kernel |

`POST /api/shell` returns `{"ok":true,"cmd":...,"output":...}` rather than a kernel ABI envelope. If the shell command was itself an `abi` request, the parsed kernel object is also included as `abi_response`.

Paths used in the HTTP API must be a single token with no whitespace. File content is limited to 1023 bytes.

## Limits that clients should assume

- One in-flight kernel command at a time; the bridge serializes traffic.
- Serial ABI lines are bounded (the kernel shell buffer is 2048 bytes).
- File content is a single VFS payload of at most 1023 bytes.
- The desktop UI is a browser client of this HTTP API. It is not a framebuffer protocol.
