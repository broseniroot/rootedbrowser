# Distribution notices

The [MIT license](../LICENSE) covers ROOTED. Each dependency retains its own terms. [Staging](../tools/stage_installer.py) records installed files, sizes and SHA-256 hashes in the installer manifest. A required notice missing from that manifest fails staging.

| Component | Source for the notice | Installed under `licenses/` |
| --- | --- | --- |
| ROOTED | [MIT](../LICENSE) | `rooted-LICENSE.txt` |
| CEF 144.0.34 | SDK `LICENSE.txt`, with a [pinned fallback](../app/licenses/cef-LICENSE.txt) from [8fc21c8](https://github.com/chromiumembedded/cef/blob/8fc21c8/LICENSE.txt) | `cef-LICENSE.txt`, plus `cef-CREDITS.html` when supplied |
| Chromium 144.0.7559.261 | [BSD license](../app/licenses/chromium-LICENSE.txt) from the [matching version](https://github.com/chromium/chromium/blob/144.0.7559.261/LICENSE) | `chromium-LICENSE.txt` |
| Node.js and bundled dependencies | `LICENSE` in the [pinned runtime archive](../tools/installer-runtime.json) | `node-LICENSE.txt` for a full installation |
| Inter | [SIL Open Font License](../app/ui-source/assets/Inter-LICENSE.txt) | `Inter-LICENSE.txt` |
| markdown-it | [MIT](../app/ui-source/vendor/markdown-it.LICENSE) | `markdown-it-LICENSE.txt` |
| Optional codec host | [libvpx and Opus notices](../tools/codec/THIRD-PARTY-NOTICES.txt) | `codec-THIRD-PARTY-NOTICES.txt` with `rooted_codec_host.exe` |
| Optional speech recognition | [whisper.cpp, ggml and model information](../tools/stt/THIRD-PARTY-NOTICES.txt) | `stt-THIRD-PARTY-NOTICES.txt` with `rooted_stt.exe` |

Windows Media Foundation supplies the platform decoders. Speech models are downloaded separately on request. Before distributing binaries, review the actual SDK credits, optional hosts, model terms and any additional bundled software. Refresh the pinned notices when upgrading the engine. The packaging checks verify file presence and content. They cannot establish that every redistribution obligation has been met.
