# TVF AI subtitle relay

This small service runs on the OMV NAS. TVF sends subtitle text to the relay;
the provider API key remains on the NAS and is never included in the IPK.

## API

- `GET /health` — health check.
- `POST /v1/translate` — authenticated translation.

Request:

```json
{"text":"Original subtitle","target":"fr"}
```

`target` is currently `fr` or `ar`. Successful response:

```json
{"text":"Texte traduit","target":"fr"}
```

The endpoint requires `Authorization: Bearer <TVF_RELAY_TOKEN>`.

## Configuration

The relay uses only Python's standard library:

- `TVF_RELAY_HOST` — bind address; default `127.0.0.1`.
- `TVF_RELAY_PORT` — listen port; default `8765`.
- `TVF_RELAY_TOKEN` — long random token used by TVF.
- `TVF_AI_URL` — OpenAI-compatible chat-completions URL.
- `TVF_AI_KEY` — provider API key (NAS only).
- `TVF_AI_MODEL` — model name; default `gpt-4o-mini`.

Example:

```sh
export TVF_RELAY_TOKEN='replace-with-a-long-random-secret'
export TVF_AI_KEY='provider-key'
export TVF_AI_MODEL='gpt-4o-mini'
export TVF_AI_URL='https://api.openai.com/v1/chat/completions'
python3 relay.py
```

Keep the service bound to localhost and expose it through a TLS reverse proxy
(e.g. nginx or Caddy). Do not expose this plain HTTP listener directly to the
Internet. Restrict access to the relay token and provider key.

## Current scope

This first increment implements text translation only. DVB bitmap OCR, TVF's
virtual subtitle tracks, client-side queue/deduplication and Arabic shaping are
separate follow-up work. No claim is made that AI subtitles are available in
the TVF player yet.
