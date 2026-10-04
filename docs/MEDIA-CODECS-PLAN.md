# ROOTED — план: H.264, AAC и другие недоступные кодеки без пересборки движка

Статус (2026-10-03): **идёт реализация в ветке `feature/media-codecs`** (см. [`docs/BRANCHES.md`](BRANCHES.md) в `main`). Готово: инструмент разведки этапа 0 и переносимое ядро этапа 1 (разбор fMP4, NAL, упаковка WebM) с тестами. Ход работ — §8. Цель №1 — Twitch. Widevine/DRM в этот план **не входит** (решение владельца).

## 1. Проблема

Официальный CEF собран без «проприетарных» кодеков. Проверено на Spotify:
`MediaSource.isTypeSupported('audio/mp4; codecs="mp4a.40.2"') === false`.

| Кодек / формат | В CEF сейчас | Где нужен | Что делаем |
|---|---|---|---|
| **H.264** (`avc1`, `avc3`) | нет | Twitch, VK Видео, Rutube, OK, большинство видеоплееров, `.mp4` по ссылке | **да** — основная цель |
| **AAC** (`mp4a.40.2` LC, `.5` HE-AAC, `.29` HE-AACv2) | нет | Twitch, почти всё видео в MP4, радио/подкасты | **да** — основная цель |
| **HEVC/H.265** (`hvc1`, `hev1`) | нет | редко (некоторые 4K/HDR-плееры) | опционально: только если в Windows установлен декодер HEVC (расширение из Store). Сами не поставляем |
| **AC-3 / E-AC-3** (`ac-3`, `ec-3`) | нет | редко (кино-сервисы, часть трансляций) | опционально: только если декодер есть в Windows |
| **MPEG-2 TS** в `<video src>` | нет | почти не встречается: сайты используют hls.js и сами перепаковывают в MP4 | не делаем |
| MP3, Opus, Vorbis, FLAC, VP8, VP9, AV1, WebM, MP4 с открытыми кодеками | есть | — | ничего не нужно |
| Зашифрованное (EME/Widevine: Spotify, Netflix…) | нет | — | **вне плана**: расшифрованный поток недоступен JS и модулям |

## 2. Почему без пересборки и без лицензий — и как именно

1. **Декодировать будет сама Windows (Media Foundation).** Декодеры H.264, AAC (а также HEVC/AC-3, если установлены) входят в Windows 10/11, патентные отчисления за них платит Microsoft. Мы вызываем их через публичный API Windows. Своих реализаций H.264/AAC не пишем и не поставляем. H.264 декодируется на видеокарте (DXVA/D3D11).
2. **Движку отдаём то, что он умеет: VP8/VP9 + Opus в WebM.** Перекодируем на лету через **libvpx** (BSD) и **libopus** (BSD), а где есть — аппаратным кодировщиком видеокарты через Media Foundation (§3.3, интерфейс кодировщика закладывается сразу).
3. **Сайт ничего не замечает.** Его плеер, как обычно, отдаёт фрагменты MP4 (H.264/AAC) в Media Source Extensions (MSE). Прослойка на странице отправляет их в нативный перекодировщик, а в настоящий `SourceBuffer` движка кладёт уже WebM. Перемотка, буфер, громкость, полноэкранный режим, картинка-в-картинке работают штатно: это настоящий `<video>` с настоящим MSE.

```
плеер сайта ──append(MP4 H.264/AAC)──▶ прослойка JS (MSE-обёртка)
                                         │ fetch POST rooted-codec://…  (двоичные данные)
                                         ▼
                        браузерный процесс: обработчик схемы rooted-codec
                                         │ именованный канал / общая память
                                         ▼
                rooted_codec_host.exe (отдельный процесс с урезанными правами)
                  разбор fMP4 → декодер Media Foundation (GPU) → кодировщик VP8/VP9 (libvpx или GPU) / libopus → WebM
                                         │
                                         ▼
        прослойка JS ──append(WebM)──▶ настоящий SourceBuffer движка ──▶ <video>
```

Отвергнутые варианты:
- *Свой декодер H.264/AAC (C++ или WebAssembly)* — огромный объём, медленно без GPU, патентные риски у H.264.
- *Подмена `ffmpeg.dll`* — в Windows-сборке CEF ffmpeg вшит в `libcef.dll`, подменять нечего.
- *Передавать декодированные кадры в страницу и кодировать через WebCodecs* — 1080p в сыром виде это около 180 МБ/с через IPC, слишком тяжело.
- *`MediaStreamTrackGenerator` (вывод кадров без перекодирования)* — дешевле по CPU, но ломает поведение плеера (нет `buffered`, перемотки). Возможен позже как экспериментальный «лёгкий режим» для эфиров (этап 7).

## 3. Компоненты

### 3.1 Прослойка на странице — `app/ui-source/codec-shim.js` (новый файл)
Вставляется до скриптов сайта во все фреймы http/https (через `RootedApp::OnContextCreated` в рендерере, как уже делается для модулей).

**На каких сайтах включается.** Пока не пройдены этапы 3–4 — **только по списку разрешённых сайтов** (Twitch, VK Видео, Rutube, OK; список в настройках), потом — по умолчанию везде со списком исключений. Причина: если ответить «H.264 есть» всем, YouTube и другие сайты с выбором VP9/AV1/H.264 могут перейти на H.264, и там, где всё играло нативно, появится лишнее перекодирование и потеря качества.

- **Ответы на проверки поддержки** (если нативный хост доступен и кодек есть в Windows):
  - `MediaSource.isTypeSupported` и `ManagedMediaSource.isTypeSupported` — `true` для `avc1/avc3/mp4a/(hvc1, ec-3, ac-3 — если есть декодер)`;
  - `navigator.mediaCapabilities.decodingInfo` — `supported:true`, **`powerEfficient:false`** (чтобы плееры с выбором предпочитали родные VP9/AV1), `smooth` по лимиту производительности (§3.5); ответы для VP9/AV1/Opus не трогаем;
  - `HTMLMediaElement.canPlayType` — для MSE-типов не используется; для `video/mp4` отвечаем `"maybe"`/`"probably"` **только после этапа 5** (иначе `<video src=".mp4">` перестанет переключаться на запасной WebM и сломается сильнее, чем сейчас);
  - `MediaSource.canConstructInDedicatedWorker` — `false`: плееры (в т.ч. Amazon IVS у Twitch) тогда держат MSE в основном потоке. Если сайт всё равно уйдёт в воркер — нужна вставка прослойки в V8-контекст воркера со стороны рендерера CEF; обёртка `Worker` через blob/`importScripts` годится только как запасной вариант (не работает с module workers и строгой CSP).
- **Обёртка `MediaSource.addSourceBuffer(type)`:** для открытых типов — оригинальный буфер без изменений. Для AAC/H.264 — «виртуальный» `SourceBuffer`, который снаружи ведёт себя как настоящий:
  - **реальные буферы создаются сразу внутри `addSourceBuffer`**, до первого append: Chromium после первого `appendBuffer` запрещает добавлять новые `SourceBuffer` (`QuotaExceededError`, проверено 2026-10-03);
  - `appendBuffer` — асинхронно: `updating=true`, события `updatestart` → `update` → `updateend` (или `error`/`abort`) приходят после перекодирования и добавления в реальный буфер;
  - `buffered`, `remove()`, `timestampOffset`, `appendWindowStart/End`, `mode`, `abort()`, `changeType()` — пробрасываются в реальный буфер с поправкой на очередь; `abort()`, смена `timestampOffset` и `changeType()` → `reset` сессии на хосте;
  - один `SourceBuffer` с двумя дорожками (`avc1,mp4a`) — внутри два реальных буфера (`video/webm` и `audio/webm`); `buffered` снаружи — **пересечение** их диапазонов.
- **Прямые ссылки `<video src="….mp4">`** (этап 5): прослойка подменяет источник на собственный MSE-конвейер — читает файл по частям (Range-запросы) и гонит его через тот же перекодировщик.
- Переключатель в настройках «Совместимость H.264/AAC» (вкл. по умолчанию) и список сайтов (разрешённые → исключения, см. выше).

### 3.2 Транспорт — схема `rooted-codec://`
> **Обновлено (§9, шаг 7):** основной транспорт — нативная функция V8 `__rootedCodec` + сообщения процессов CEF (CSP сайтов может запретить fetch на чужую схему). Схема ниже — запасной вариант.

- Регистрируется как стандартная, безопасная, с CORS и fetch (`CEF_SCHEME_OPTION_STANDARD | SECURE | CORS_ENABLED | FETCH_ENABLED`), обработчик — `CefResourceHandler` в браузерном процессе.
- `POST rooted-codec://s/<session>/init` — init-сегмент (`moov`), ответ: параметры дорожек, WebM init-сегменты или ошибка «кодек недоступен».
- `POST rooted-codec://s/<session>/append` — любые байты, которые плеер передал в `appendBuffer` (не обязательно целые боксы), ответ: готовые WebM-кластеры по дорожкам (может быть пустым, если фрагмент ещё не дошёл).
- `POST …/reset`, `…/close` — сброс после перемотки, `abort()`, смены качества; закрытие.
- Сессии привязаны к вкладке (идентификатор браузера) и закрываются при закрытии или навигации вкладки.
- Токен на страницу (выдаётся при `OnContextCreated`) отсекает чужие вкладки, но **не защищает от самой страницы**: прослойка живёт в её мире, и любой сайт может передать ей специально испорченный MP4. Настоящая защита — лимиты (размер запроса, число сессий на вкладку, очередь) и хост с урезанными правами (§3.3).

### 3.3 Перекодировщик — `rooted_codec_host.exe` (новый процесс)
- Устроен как `rooted_module_host`: отдельный процесс, связь по именованному каналу и общей памяти, перезапуск при падении, Job Object (лимит памяти, **запрет дочерних процессов**). Дополнительно — **урезанные права**: low integrity (или AppContainer), restricted token, без доступа к профилю. Он разбирает данные с любого сайта, а песочницы Chromium у него нет.
- **Сессия хранит состояние** (один демультиплексор, декодер и кодировщик на дорожку на всё время сессии). Плеер Twitch в режиме низкой задержки добавляет куски по несколько сотен миллисекунд, и они **не начинаются с ключевого кадра**. Поэтому:
  - ключевой кадр в выходном потоке ставится **только там, где во входе IDR/IRAP** (`H264SampleHasIdr`/`HevcSampleHasIrap`), а не в начале каждого append;
  - сброс состояния — только по `reset`.
- `app/src/codec/fmp4.cc` — **готово**. Потоковый разбор фрагментированного MP4: байты в любом разбиении, `ftyp/moov/trak/tkhd/edts/mdhd/hdlr/stsd(avcC, hvcC, esds→AudioSpecificConfig, dac3/dec3, dOps, vpcC, av1C, sinf/frma)/mvex/trex`, `moof/traf/tfhd/tfdt/trun`, `mdat`; лимиты на размеры и число сэмплов; `ResetParserState()` для `abort()`.
- `app/src/codec/nal.cc` — **готово**. Длина-префикс → Annex B (вход декодера MF), SPS/PPS/VPS из avcC/hvcC, поиск IDR/IRAP.
- `app/src/codec/webm_muxer.cc` — **готово**. Init-сегмент (EBML + Segment неизвестного размера + Info + Tracks) и кластеры; новый кластер на каждом ключевом кадре; последний кадр кластера — `BlockGroup` с `BlockDuration` (иначе браузер угадывает длительность и появляются разрывы в `buffered`); `CodecDelay`/`SeekPreRoll`/`DiscardPadding` для Opus; `BuildOpusHead`.
- `app/src/codec/mf_decoder.cc` — декодеры Media Foundation (MFT):
  - видео: H.264 (`CLSID_MSH264DecoderMFT`), HEVC (через `MFTEnumEx`, если установлен); D3D11-ускорение (`MF_SA_D3D11_AWARE`), выход NV12;
  - звук: AAC (`CLSID_MSAACDecMFT`, `MF_MT_USER_DATA` = `HEAACWAVEINFO` + AudioSpecificConfig из `esds`), AC-3/E-AC-3 (через `MFTEnumEx`, если есть); выход PCM float;
  - метки времени сохраняются; B-кадры переупорядочивает сам декодер.
- `app/src/codec/video_encoder.h` — **интерфейс кодировщика с первого дня**, реализации:
  - `VpxEncoder` (libvpx): **VP9 realtime** (`speed 8–9`, `row-mt`, tile-columns) — при той же скорости заметно лучше VP8; VP8 (`cpu-used 8–12`) — запасной вариант;
  - `MfHardwareEncoder` (этап 7): AV1 (RTX 40, Arc, RDNA3) или VP9 (Intel) через MFT видеокарты, если такой есть;
  - битрейт ≈ **1,5–2×** исходного H.264 (VP8 и realtime-режимы сжимают хуже H.264 High).
- `app/src/codec/opus_encoder.cc` — libopus, 48 кГц, 128–192 кбит/с стерео. **Звук непрерывный:** один кодировщик и один ресемплер 44,1 → 48 кГц на всю сессию, задержка кодировщика (pre-skip) компенсируется один раз через `CodecDelay`, метки времени считаются по сэмплам, а не по сегментам. Иначе на каждом стыке сегментов — щелчок/пауза (кадры AAC 1024 сэмпла и Opus 20 мс не совпадают по границам). Многоканальный звук (5.1 из AC-3) — сведение в стерео (этап 6).
- Режим «не успеваем»: при отставании от реального времени отвечаем странице статусом `slow` — прослойка начинает отвечать `smooth:false` для высоких качеств, плеер переключается ниже.

### 3.4 Сборка и CI
- Зависимости: **libvpx** и **opus** через vcpkg (`x64-windows-static`), кэш vcpkg в `installer.yml`.
- Системные библиотеки Windows: `mfplat`, `mfuuid`, `mf`, `wmcodecdspuuid`, `d3d11`, `dxgi` — ничего не поставляем.
- Новая цель CMake `rooted_codec_host`; файл попадает в установщик рядом с `rooted.exe`; `THIRD-PARTY-NOTICES` дополняется лицензиями libvpx и Opus (BSD).
- **Windows CI:** на `windows-latest` (Windows Server) декодеры MF могут отсутствовать без компонента `Server-Media-Foundation` — проверить и при необходимости ставить (`Install-WindowsFeature Server-Media-Foundation`) до тестов декодирования. Тесты: эталонные ролики (H.264 baseline/main/high, AAC-LC/HE-AAC) через `rooted_codec_host --file`.
- **Linux CI (`checks.yml`)** — уже работает для переносимого ядра: `app/tests/codec_core_offline.py` (сборка g++ с ASan/UBSan, где есть; синтетические потоки, ошибки, 4000 испорченных входов; при наличии ffmpeg — сверка с ffprobe до CRC32 каждого сэмпла, Annex B → декодирование, WebM → побитно одинаковые кадры). В `checks.yml` ffmpeg ставится шагом `Test dependencies` (коммит `ba32b1c`), поэтому сверки идут и в CI. Без ffmpeg тест не падает, а пишет `SKIP real-media checks`. Позже — node-тесты прослойки (`SourceBuffer` с моками) и браузерный тест MSE в Chromium.
- **Фаззинг** `fmp4.cc` в CI: сейчас — детерминированные мутации в self-test; дальше — libFuzzer-цель (clang) с корпусом из эталонных файлов.

### 3.5 Производительность — ожидания и лимиты
- Декодирование H.264 — на видеокарте, почти бесплатно.
- Кодирование VP9/VP8 — процессор. Ориентиры для realtime libvpx на 6–8-ядерном CPU: 720p60 и 1080p30 — уверенно, 1080p60 — на грани (до 40–60% CPU). Поэтому:
  - лимит по умолчанию — **1080p30 / 720p60**, через `mediaCapabilities.smooth` плеер выбирает качество сам; в настройках можно поднять до «Источник»;
  - аппаратный кодировщик видеокарты (этап 7) снимает это ограничение там, где он есть.
- Задержка: плюс время перекодирования одного куска (у Twitch LL куски маленькие, поэтому стоит держать сессии непрерывными, см. §3.3).
- Память: не больше двух кусков в работе на дорожку.

## 4. Этапы внедрения

Каждый этап — отдельная версия; работа идёт в `feature/media-codecs`, в `main` — через PR после проверки владельцем (см. `docs/BRANCHES.md`).

| Этап | Что | Результат / критерий готовности | Оценка | Статус |
|---|---|---|---|---|
| **0. Разведка** | Записать, как спрашивает Twitch (`isTypeSupported`, `mediaCapabilities`, воркер или основной поток, размер и границы кусков, есть ли ключевой кадр в начале куска). В ROOTED: `video/webm; codecs="vp8"`/`"vp9"`, `opus` — `true`; MP4-контейнер с открытыми кодеками (`video/mp4; codecs="vp09…"`, `audio/mp4; codecs="opus"`/`"flac"`) — если да, можно отдавать fMP4 вместо WebM | отчёты `codec-probe-*.json` (Chrome и ROOTED) и выводы в §8 | 1 день | ROOTED: таблица поддержки получена (§8); ждём полный отчёт из Chrome (размеры кусков, ключевые кадры, воркер, запросы) |
| **1. Перекодировщик (C++)** | `rooted_codec_host`: fmp4 + NAL + WebM (готово) + MF-декодеры + кодировщики + урезанные права; утилита `rooted_codec_host --file in.mp4 out.webm` | эталонные ролики перекодируются, файл играет в ROOTED; тесты в CI зелёные | 2 недели | переносимое ядро готово |
| **2. Транспорт** | схема `rooted-codec://`, сессии, токен, лимиты, перезапуск процесса | из консоли страницы fetch init/append возвращает WebM | 3–4 дня | — |
| **3. Прослойка MSE** | `codec-shim.js`: ответы о поддержке (список сайтов) и виртуальный `SourceBuffer` | **Twitch: эфир (в т.ч. низкая задержка) и записи играют, смена качества и перемотка работают** | 2 недели | — |
| **4. Совместимость** | hls.js, dash.js, Shaka, Video.js, VK Видео, Rutube, OK; воркеры; `changeType`; `sequence`-режим; несколько `SourceBuffer`; YouTube не переходит на H.264 | все сайты из списка тестов играют | 1–1,5 недели | — |
| **5. `.mp4` по ссылке** | MSE-конвейер для `<video src>` и прямого открытия `.mp4` во вкладке; после этого — `canPlayType` для `video/mp4` | файлы H.264/AAC открываются и перематываются | 1 неделя | — |
| **6. Опциональные кодеки** | HEVC и AC-3/E-AC-3 — только если декодер найден в Windows; сведение 5.1 в стерео | на ПК с расширением HEVC ролики играют | 3–4 дня | — |
| **7. Оптимизация** | аппаратное кодирование; режим низкой задержки; «лёгкий режим» через `MediaStreamTrackGenerator` | CPU и задержка на Twitch 1080p60 приемлемы | 1–2 недели | — |

Итого: около 6–8 недель работы частями; этапы 3–4 скорее затянутся. Twitch — после этапа 3.

## 5. Тест-план (вживую, Windows)
- Twitch: эфир 720p60 и 1080p60 (обычный и с низкой задержкой), записи (VOD), клипы, смена качества во время эфира, пауза/перемотка, театральный и полноэкранный режим, картинка-в-картинке, звук после сворачивания окна, **нет щелчков на стыках**.
- VK Видео, Rutube, OK, сайты на hls.js/dash.js (демо-страницы), прямые `.mp4`.
- **YouTube с включённой прослойкой играет VP9/AV1, как раньше** (в «Статистике для сисадминов» нет `avc1`).
- Нагрузка: CPU/GPU при 1080p60; две вкладки с видео; закрытие вкладки во время воспроизведения (сессия закрывается).
- Падение `rooted_codec_host` (убить процесс вручную) — видео показывает ошибку и восстанавливается после перезагрузки страницы, браузер не падает.
- Выключенный переключатель «Совместимость H.264/AAC» — поведение как сейчас.

## 6. Риски
- **CPU на 1080p60** — главный риск; смягчение: VP9 realtime, лимит качества через `mediaCapabilities`, затем аппаратное кодирование.
- **Изменение выбора формата на сайтах, которые сейчас работают** — смягчение: список разрешённых сайтов, `powerEfficient:false`, `canPlayType` только после этапа 5.
- **Испорченный MP4 с сайта** — смягчение: проверки границ и лимиты в разборщике, фаззинг, хост с урезанными правами.
- **Плееры, проверяющие кодеки нестандартно** (`MediaRecorder`, WebCodecs `VideoDecoder.isConfigSupported`) — по мере обнаружения (разведка их записывает) добавляем ответы в прослойку.
- **Изменения у Twitch** — прослойка работает на уровне стандартного MSE, а не кода Twitch.
- **Windows N/KN** — без Media Feature Pack нет Media Foundation; прослойка честно отвечает «не поддерживается».
- **Лицензии:** только системные декодеры Windows и BSD-библиотеки (libvpx, libopus).

## 7. Разведка (этап 0): как запустить

Нужен Node и Playwright (`cd app/tests && npm ci`, один раз).

```powershell
# 1. Как Twitch ведёт себя там, где H.264 есть (настоящий Chrome или Edge):
node tools/codec/codec-probe-run.mjs https://www.twitch.tv/<канал> --browser chrome --seconds 90
# 2. Что видит ROOTED (включить CDP в Automation API, порт — из настроек):
node tools/codec/codec-probe-run.mjs https://www.twitch.tv/<канал> --cdp http://127.0.0.1:9222 --seconds 30
```

Окно открывается видимым: за время записи нажать «Начать просмотр», если есть, переключить качество, перемотать запись. Отчёт — `codec-probe-<сайт>-<браузер>.json` (положить в `reports/` этой ветки). Если CDP к ROOTED не подключается — открыть DevTools (F12) на любой вкладке, вставить содержимое `tools/codec/codec-probe.js` и выполнить `__rootedCodecProbe.supportMatrix()`.

Что смотрим в отчёте: `sourceBuffers[].type` и `worker`; `summary.mediaStartingWithoutKeyframe` и `sizeMedian`/`gapMedianMs` (куски LL); `queries` (что именно спрашивают, в т.ч. `decodingInfo` и WebCodecs); `supportMatrix` в ROOTED (VP9/Opus в WebM и MP4).

## 8. Ход работ

| Дата | Что | Где |
|---|---|---|
| 2026-10-03 | Влита `perf/design-snapshot` (PR #6, `e5b7e66`): ветка кодеков — полная сборка для проверки | — |
| 2026-10-03 | Расписано по шагам, что осталось и как делать; транспорт меняется с `fetch rooted-codec://` на нативную функцию V8 (CSP сайтов) | §9 |
| 2026-10-03 | Ветка `feature/media-codecs` от тестовой `feature/viz-order-tab-close` | — |
| 2026-10-03 | План дополнен по итогам разбора: непрерывные сессии и ключевые кадры только по IDR, непрерывный звук, список разрешённых сайтов и `powerEfficient:false`, `canPlayType` после этапа 5, урезанные права и фаззинг хоста, интерфейс кодировщика (VP9/аппаратный) с этапа 1, MF на Windows Server в CI | этот файл |
| 2026-10-03 | Этап 0: инструмент разведки | `tools/codec/codec-probe.js`, `tools/codec/codec-probe-run.mjs`, тест `app/tests/codec_probe_offline.mjs` |
| 2026-10-03 | Этап 1, переносимое ядро: разбор fMP4, NAL, упаковка WebM | `app/src/codec/{fmp4,nal,webm_muxer}.{h,cc}`, тест `app/tests/codec_core_offline.{cc,py}` |
| 2026-10-03 | Проверено в песочнице (Linux): разбор совпадает с ffprobe для каждого сэмпла (pts, dts, размер, ключевой кадр, CRC32) — целиком и при подаче кусками по 1–5 байт, в т.ч. CMAF по одному кадру; Annex B декодируется ffmpeg без ошибок; WebM после перепаковки (VP8, Opus) даёт побитно те же кадры; WebM из упаковщика играет через MSE в Chromium без разрывов в `buffered`. Найдено: Chromium запрещает `addSourceBuffer` после первого append → реальные буферы создавать сразу (§3.1) | — |
| 2026-10-03 | CI: установка ffmpeg в `checks.yml` — сверки с ffprobe/ffmpeg идут и в CI | `.github/workflows/checks.yml` |
| 2026-10-03 | Этап 0, ROOTED на Twitch (Amazon IVS Player SDK 1.57.0, воркер `amazon-ivs-wasmworker`): ошибка `Error #4000` / `ErrorNotSupported code 0 - No playable format` (ожидаемо). MSE `false` и `canPlayType ''` для `avc1`/`avc3`/`hvc1`/`hev1`/`mp4a.40.2`/`.5`/`.29`/`ac-3`/`ec-3`/`mp2t`. MSE `true` и `probably` для `audio/mpeg`, WebM VP8/VP9/AV1/Opus/Vorbis, **`video/mp4` с `vp09`/`av01`, `audio/mp4` с `opus`/`flac`** → хост может отдавать fMP4 (VP9/AV1 + Opus) вместо WebM. Отчёт из Chrome ещё не получен | — |
| 2026-10-04 | Шаги 1–5: цель CMake `rooted_codec_host` (vcpkg: libvpx, opus, `x64-windows-static`), декодеры Media Foundation H.264/AAC, VP9 (libvpx, realtime CBR) и Opus, свой ресемплер, конвейер сессии, обычный (не fragmented) MP4, утилита `--file`, тесты `codec-tests.ps1` в CI-сборке установщика | `app/src/codec/*`, `vcpkg.json`, `tools/ci/*`, `app/tests/codec_pipeline_offline.py` (`9e233a1`) |
| 2026-10-04 | Шаги 6–8: канал хоста (именованный канал, урезанный токен + низкий уровень целостности, Job), мост в браузере, транспорт рендерер ↔ браузер (`CefProcessMessage`, крупные данные — общая память), прослойка MSE `codec-shim.js`, самопроверка `--selftest` / `__rootedCodec.selfTest()`, настройки «Видео» | `codec_bridge.*`, `codec_renderer.*`, `codec_messages.h`, `codec/selftest.*`, `codec/pipe_io_win.h`, `ui-source/codec-shim.js`, тесты `codec_shim_offline.mjs`, `codec_shim_browser.mjs` |
| 2026-10-04 | Проверено в песочнице (Linux, без Windows): конвейер с поддельными декодерами и настоящими libvpx/libopus (fMP4, обычный MP4, CMAF по кадру, мелкие куски, смена разрешения) — ffmpeg декодирует результат без ошибок; прослойка в настоящем Chromium MSE: воспроизведение и перемотка через VP9/Opus-буферы; `--selftest` проходит. **Не проверено:** декодеры MF, запуск хоста с урезанными правами, канал и хуки CEF — только проверка синтаксиса (mingw) и CI-сборка | — |
| 2026-10-04 | Первый прогон CI на Windows: `rooted.exe` с хуками и `rooted_codec_host` собираются; MF-декодеры H.264/AAC/AC-3/E-AC-3 найдены; 5 роликов перекодированы, VP9 декодируется чисто, длина звука верная. Найдено: лишние ключевые кадры в роликах без B-кадров (все IDR на месте; причина выясняется — добавлен `ROOTED_CODEC_DEBUG`), HE-AAC нельзя сделать GPL-сборкой ffmpeg (заменён на AAC-LC 48 кГц моно), нефатальный провал тестов ронял шаг кодом выхода — исправлено | `tools/ci/*`, `vpx_encoder.cc`, `session.cc` |
| 2026-10-04 | Проверка владельцем: на Twitch `Error #4000`. Причина: IVS Player 1.57 по удалённому конфигу (`features.mseInWorkers`) строит MediaSource **внутри своего воркера**, если там `MediaSource.canConstructInDedicatedWorker` — а прослойка в воркерах не работает. Исправлено: на сайтах из списка `new Worker()` запускает скрипт воркера с преамбулой, которая выключает MSE в воркере (`canConstructInDedicatedWorker=false`, без `MediaSourceHandle`), плеер остаётся на основном потоке. Проверено вживую: headless Chromium + настоящий twitch.tv + прослойка + конвейер (Linux, синтетические декодеры): 45 с эфира, `currentTime` растёт, 1500 добавлений через хост, без ошибок; без исправления плеер уходит в воркер мимо прослойки | `codec-shim.js`, `app/tests/codec_twitch_live.mjs`, `app/tests/codec_stdio_server.cc` |
| 2026-10-04 | Ошибка шага 6, **потеря данных**: `RootedCodecInitialize()` читал настройку внутри `CefInitialize`, до `RootedStorage::SetDataDir()`; хранилище помечалось загруженным пустым, и следующие сохранения перезаписали `history.json` / `settings.json` (закладки — если менялись). Исправлено в двух местах: хранилище не считается загруженным без папки и не сохраняет незагруженное; чтение настроек перенесено в отложенную проверку | `storage.cc`, `codec_bridge.cc` |
| 2026-10-04 | Повторная проверка владельцем (сборка с `efdecce`): снова `Error #4000`, в консоли `ErrorNotSupported code 0 - No playable format`; `selfTest()` — ok, в `codec.log` ни одной сессии. Причина: воркер IVS сам проверяет форматы — `navigator.mediaCapabilities.decodingInfo()` (и `MediaSource.isTypeSupported`) **внутри воркера**, где прослойки не было, и отбрасывает все H.264-варианты. Прошлая живая проверка этого не поймала: в Chromium для тестов H.264 есть, а запрет «как в CEF» ставился только на основной поток. Исправлено: преамбула воркера отвечает про H.264/AAC так же, как основной поток (`isTypeSupported`, `decodingInfo` с `powerEfficient:false`, лимит плавности), функции выглядят родными. Тесты теперь запрещают H.264 и в воркерах (`codec_cef_emulation.js`): старая прослойка воспроизводит ровно ошибку владельца (`No playable format`, #4000, 0 сессий), новая — 45 с эфира, ≈ 1430 добавлений, без ошибок | `codec-shim.js`, `app/tests/codec_cef_emulation.js`, `codec_shim_browser.mjs`, `codec_twitch_live.mjs` |
| 2026-10-04 | **Проверка владельцем (сборка с `d94e605`): Twitch играет.** Нагрузка браузера на CPU ≈ 10–20 % (Ryzen 5 3500U), 1080p на этом процессоре не успевает. Найдена ошибка: пауза на эфире → другая вкладка (YouTube) → возврат → «Играть» → `Error #4000`, лечится перезагрузкой. Причина: после долгой паузы IVS удаляет буфер и начинает шкалу времени эфира заново с 0 (новый init + фрагменты с `tfdt=0`, без `abort()` и `timestampOffset`) — для MSE это законно, а хост требовал монотонного времени: `mux: timestamps went backwards` → ошибка буфера → #4000. Исправлено: если время декодирования дорожки пошло назад, хост начинает для неё новую шкалу (сброс декодера и кодировщика, следующий кадр — ключевой, новый WebM-муксер); так же покрыта перемотка назад без `abort()`. Проверено: офлайн (`codec_pipeline_offline.py`, клип, добавленный дважды подряд; без исправления — та же ошибка) и вживую (`codec_twitch_live.mjs`, `SCENARIO=pause PAUSE_S=90`: без исправления — та же ошибка, с ним — после паузы 30 с воспроизведения без ошибок) | `session.cc`, `codec_pipeline_offline.py`, `codec_twitch_live.mjs` |
| 2026-10-04 | Решение владельца: разрешение кодирования не снижаем; **аппаратное декодирование H.264/HEVC** (D3D11/DXVA) с настройкой «Аппаратное декодирование» (`codecGpu`, по умолчанию вкл.; выкл. → `--no-gpu`). `mf_decoder.cc`: общее D3D11-устройство (`D3D11_CREATE_DEVICE_VIDEO_SUPPORT`, `ID3D10Multithread`), `MFT_MESSAGE_SET_D3D_MANAGER` до `SetInputType`, копия NV12 через staging-текстуру; откат на CPU при любой ошибке (до следующего IDR кадры теряются, GPU выключается до перезапуска хоста). Проба хоста: поля `gpu` / `gpuNote`, строка `video decoding: …` в `codec.log`; флаг `gpu` (бит 1) в ответе на append → `__rootedCodec.decoder()`; `selfTest()` → `decoder`. Проверено: MinGW `-fsyntax-only -Wall -Wextra`, тесты Linux (путь CPU). **На Windows не собрано и не проверено** | `mf_decoder.cc`, `platform.h`, `media_types.h`, `session.*`, `selftest.cc`, `codec_host_ipc.*`, `codec_host_main.cc`, `codec_renderer.cc`, `codec_bridge.cc`, `storage.cc`, `build.py`, `pages.js`, `codec-shim.js`, `CMakeLists.txt` (d3d11, dxgi) |
| дальше | Проверка владельцем на Windows (§9, «Как проверить»), затем этапы 4–7 из §4 | §9 |

## 9. Что осталось и как делать — по шагам

Состояние на 2026-10-04. **Шаги 1–8 написаны** (код в этой ветке), на Linux проверено всё, что можно проверить без Windows; на Windows ещё не запускалось — см. «Как проверить» и «Как реализовано» ниже. Исходный план шагов оставлен без изменений.

| Шаг | Что | Новые файлы | Проверка владельцем | Оценка |
|---|---|---|---|---|
| 1 | Зависимости и цель CMake `rooted_codec_host` | `app/src/codec/CMakeLists` (или блок в `app/CMakeLists.txt`), `vcpkg.json` | — | 1–2 дня — **написано** |
| 2 | Декодеры Windows: H.264 и AAC | `mf_decoder.{h,cc}` | — | 3–4 дня — **написано** |
| 3 | Кодировщики VP9 и Opus | `video_encoder.h`, `vpx_encoder.cc`, `opus_encoder.{h,cc}`, `resampler.{h,cc}` | — | 3–4 дня — **написано** |
| 4 | Конвейер сессии: MP4 → кадры → WebM | `session.{h,cc}` | — | 2–3 дня — **написано** |
| 5 | Утилита `rooted_codec_host --file` и тесты на Windows | `codec_host_main.cc`, `tools/ci/codec-tests.ps1` | **да**: `.mp4` → два `.webm`, оба играют в ROOTED | 2 дня — **написано** |
| 6 | Процесс-хост: канал, урезанные права, перезапуск | `codec_host_ipc.{h,cc}`, `codec_bridge.{h,cc}` (браузер) | — | 3–4 дня — **написано** |
| 7 | Транспорт страница ↔ браузер | `codec_renderer.{h,cc}` (рендерер) | из консоли страницы `__rootedCodec.selfTest()` возвращает WebM | 3 дня — **написано** |
| 8 | Прослойка MSE на странице | `app/ui-source/codec-shim.js` → `codec_shim.generated.h` | **да: Twitch играет** (эфир, запись, смена качества, перемотка) | 2 недели — **написано, ждёт проверки** |
| 9 | Совместимость, `.mp4` по ссылке, опции, оптимизация | — | список сайтов из §5 | этапы 4–7 из §4 |

Правило для всех шагов: `rooted.exe` не меняется до шага 6, поэтому дизайн, анимации и остальные функции браузера шаги 1–5 задеть не могут.

### Шаг 1. Зависимости и сборка
- **libvpx** и **opus** — через vcpkg, триплет `x64-windows-static` (статически, без лишних DLL рядом с `rooted.exe`). Манифест `vcpkg.json` в корне: `{"dependencies":["libvpx","opus"]}`. В `cmake` — `-DCMAKE_TOOLCHAIN_FILE=%VCPKG_ROOT%/scripts/buildsystems/vcpkg.cmake -DVCPKG_TARGET_TRIPLET=x64-windows-static`.
- Цель `rooted_codec_host` (консольная подсистема для `--file`, окна нет): исходники `app/src/codec/*.cc`, библиотеки `mfplat mfuuid mf wmcodecdspuuid d3d11 dxgi ole32` + `unofficial::libvpx` / `Opus::opus`. **Без** `libcef.dll`: хост не зависит от CEF.
- Опция `ROOTED_CODECS` (по умолчанию `ON`). Если vcpkg не найден — цель не собирается, а `rooted.exe` собирается как раньше (сборка у владельца не ломается).
- Установщик: `rooted_codec_host.exe` кладётся рядом с `rooted.exe` (`stage_installer.py` + манифест удаления), в `THIRD-PARTY-NOTICES` — лицензии libvpx и Opus (BSD).
- CI на Windows: workflow-файлы автоматический токен не правит (см. шапку `installer.yml`), поэтому шаги идут в `tools/ci/installer-ci.ps1` (`-Step build` собирает и хост; кэш vcpkg — `%LOCALAPPDATA%\vcpkg\archives`).

### Шаг 2. Декодеры Windows (Media Foundation) — `mf_decoder.{h,cc}`
Интерфейс (один объект на дорожку на всю сессию):
```cpp
class VideoDecoder { // H.264, позже HEVC
  bool Configure(const TrackInfo& track);              // из InitSegment
  bool Decode(const Sample& s, std::vector<VideoFrame>* out); // 0..n кадров
  void Flush();                                        // reset сессии: выбросить всё
  bool Drain(std::vector<VideoFrame>* out);            // конец потока: отдать хвост
};
struct VideoFrame { int64_t pts_100ns; int64_t duration_100ns; int w, h; std::vector<uint8_t> nv12; int stride; };
class AudioDecoder { /* то же для AAC → PCM float, interleaved */ };
```
Как сделать:
1. `MFStartup(MF_VERSION, MFSTARTUP_LITE)` один раз на процесс; COM — `CoInitializeEx(COINIT_MULTITHREADED)` в каждом рабочем потоке.
2. **H.264:** `CoCreateInstance(CLSID_MSH264DecoderMFT)`. Входной тип: `MFMediaType_Video` + `MFVideoFormat_H264`, `MF_MT_FRAME_SIZE` из `tkhd`/SPS, `MF_MT_INTERLACE_MODE = Progressive`. Выходной: перебрать `GetOutputAvailableType`, взять `MFVideoFormat_NV12`. Включить `CODECAPI_AVLowLatencyMode = TRUE` (Twitch LL — без лишней задержки декодера).
3. Вход декодера — Annex B: перед первым сэмплом и после каждого нового init-сегмента (`TakeInitChanged()`) добавить SPS/PPS (`AvcConfigToAnnexB`), затем сам сэмпл (`LengthPrefixedToAnnexB`). Время — в единицах 100 нс: `pts * 10'000'000 / timescale` (через 128-бит или деление по частям — без переполнения), `MFSetSampleTime`/`SetSampleDuration`. Ключевой кадр — `MFSampleExtension_CleanPoint`.
4. Цикл: `ProcessInput` → пока `ProcessOutput` отдаёт кадры, забирать их; `MF_E_TRANSFORM_NEED_MORE_INPUT` — подать следующий сэмпл; `MF_E_TRANSFORM_STREAM_CHANGE` — заново выбрать выходной тип (смена разрешения при смене качества) и сообщить конвейеру новый размер. B-кадры декодер переупорядочивает сам — на выходе кадры по возрастанию pts.
5. `Flush()` = `MFT_MESSAGE_COMMAND_FLUSH`; `Drain()` = `MFT_MESSAGE_COMMAND_DRAIN` и забрать остаток.
6. Ускорение видеокартой (D3D11, `MF_SA_D3D11_AWARE` + `IMFDXGIDeviceManager`) — **на этапе 7**, сначала программный выход NV12 в обычной памяти: проще, и для 1080p декодер Windows справляется сам.
7. **AAC:** `CoCreateInstance(CLSID_MSAACDecMFT)`. Вход: `MFAudioFormat_AAC`, `MF_MT_AAC_PAYLOAD_TYPE = 0` (сырые кадры), `MF_MT_AUDIO_SAMPLES_PER_SECOND`/`NUM_CHANNELS` из `TrackInfo`, `MF_MT_USER_DATA` = 12 байт хвоста `HEAACWAVEINFO` (`wPayloadType=0`, `wAudioProfileLevelIndication=0xFE`, `wStructType=0`, остальное 0) + AudioSpecificConfig (`track.codec_config`). Выход: `MFAudioFormat_Float`. HE-AAC (SBR) декодер Windows раскрывает сам — частота на выходе может быть вдвое выше заявленной: брать её из выходного типа, а не из `esds`.
8. Если декодера нет (Windows N без Media Feature Pack, Server без `Server-Media-Foundation`) — `Configure` возвращает ошибку `codec-unavailable`; прослойка тогда отвечает сайту «не поддерживается» (как сейчас), ничего не ломается.

### Шаг 3. Кодировщики — `video_encoder.h`, `vpx_encoder.cc`, `opus_encoder.{h,cc}`
```cpp
class VideoEncoder {  // реализации: VpxEncoder (VP9, запасной VP8), позже MfHardwareEncoder
  virtual bool Configure(int w, int h, double fps, int bitrate_kbps) = 0;
  virtual bool Encode(const VideoFrame& f, bool force_keyframe, std::vector<EncodedFrame>* out) = 0;
  virtual bool Flush(std::vector<EncodedFrame>* out) = 0;
  virtual const char* WebmCodecId() const = 0;  // "V_VP9" / "V_VP8"
};
```
**VP9 (libvpx):** `vpx_codec_enc_config_default(vpx_codec_vp9_cx())`, затем `g_w/g_h`, `g_timebase = 1/1000` (мс; точность pts сохраняем сами), `rc_end_usage = VPX_CBR`, `rc_target_bitrate` ≈ 1,5–2× исходного (по размеру сэмплов за последние 2 с), `g_lag_in_frames = 0` (без задержки), `g_threads` = ядра−1 (не больше 8), `kf_mode = VPX_KF_DISABLED` (ключевые кадры ставим только сами). Контролы: `VP8E_SET_CPUUSED 8` (1080p60 — 9), `VP9E_SET_ROW_MT 1`, `VP9E_SET_TILE_COLUMNS` = log2(ширина/256), `VP9E_SET_AQ_MODE 3`, `VP9E_SET_FRAME_PARALLEL_DECODING 1`. Вход: libvpx принимает NV12 (`VPX_IMG_FMT_NV12`) — без конвертации; если сборка vcpkg без NV12 — конвертировать в I420 (простая перестановка плоскости UV).
- **Ключевой кадр** (`VPX_EFLAG_FORCE_KF`) — только когда во входе IDR (`H264SampleHasIdr`, флаг передаёт конвейер). Так перемотка и смена качества работают (плеер начинает с IDR), а куски LL без IDR стоят дёшево.
- Смена разрешения → `vpx_codec_destroy` + новый `Configure`, первый кадр — ключевой; конвейер выпускает новый WebM init-сегмент (новые `width/height` в `Tracks`).
**Opus (libopus):** `opus_encoder_create(48000, channels, OPUS_APPLICATION_AUDIO)`, `OPUS_SET_BITRATE(160000)` для стерео, `OPUS_SET_COMPLEXITY(8)`, кадр 20 мс (960 сэмплов). `OPUS_GET_LOOKAHEAD` → pre-skip → `BuildOpusHead` и `codec_delay_ns` в `WebmTrackConfig` (один раз на сессию).
- **Ресемплер** 44,1/22,05 кГц → 48 кГц (`resampler.{h,cc}`): DSP Windows `CLSID_CResamplerMediaObject` (входит в Windows, без новых зависимостей) или speexdsp (BSD) из vcpkg, если с DSP будут проблемы. Один ресемплер и один кодировщик на всю сессию — иначе щелчки на стыках (§3.3).
- Время звука считаем по счётчику сэмплов от первого pts сессии: `ts_ns = start_ns + samples_out * 1e9 / 48000` — не по сегментам.
- Больше 2 каналов (5.1) — сведение в стерео перед кодированием (этап 6; для AAC с Twitch всегда стерео).

### Шаг 4. Конвейер сессии — `session.{h,cc}`
Одна сессия = один виртуальный `SourceBuffer` страницы.
```cpp
class Session {
  bool Init(const uint8_t* d, size_t n, InitResult* out);     // init-сегмент → дорожки + WebM init
  bool Append(const uint8_t* d, size_t n, AppendResult* out); // любые байты → WebM кластеры по дорожкам
  void Reset();  // abort / смена timestampOffset / changeType: ResetParserState + Flush декодеров и кодировщиков
};
struct TrackOutput { uint32_t track_id; bool video; std::vector<uint8_t> init; /*не пусто, если сменился*/ std::vector<uint8_t> media; };
```
- Поток: `Fmp4Demuxer::Append` → `TakeSamples()` → по `track_id` в декодер → кадры в кодировщик → `WebmMuxer::MediaSegment` → `TrackOutput.media`.
- **Время выхода = время входа.** pts в WebM (нс) = pts исходного сэмпла (с учётом `edit_media_time`). Тогда `buffered`, перемотка и `timestampOffset` у реального буфера совпадают с тем, что ждёт плеер. Кодировщик без B-кадров, поэтому выход монотонный; если вдруг нет (ошибка сайта) — кадр отбрасывается, а не ломает `MediaSegment`.
- Кадры, ещё сидящие в декодере (задержка 1–3 кадра), уходят в следующем append — это нормально; `Drain` — только по концу потока (`endOfStream`) или закрытию.
- Если в init-сегменте открытый кодек (VP9/Opus/AAC без видео и т.д.) — сессия его не трогает: прослойка такие типы вообще не перехватывает.
- Лимиты: размер одного append ≤ 16 МБ, готовых кадров в очереди ≤ 2 куска на дорожку, на вкладку ≤ 4 сессии; превышение — ошибка `limit`, прослойка отдаёт плееру `error`.
- **Вариант на будущее (из разведки, §8):** движок ROOTED принимает и `video/mp4; codecs="vp09…"` / `audio/mp4; codecs="opus"`. Если с WebM найдутся проблемы (например, разрывы `buffered` на LL), можно выводить fMP4 с VP9/Opus — добавить `fmp4_muxer.cc` за тем же интерфейсом. Пока остаёмся на WebM: упаковщик готов и проверен.

### Шаг 5. Утилита `--file` и тесты на Windows — первая проверка владельцем
- `rooted_codec_host --file in.mp4 out` → `out.video.webm` + `out.audio.webm` (у каждого WebM одна дорожка — так же, как в браузере). Ключи: `--chunk N` (подавать файл кусками по N байт, как плеер), `--vp8`, `--bitrate`. Обычный (не фрагментированный) MP4 утилита сначала читает целиком (moov + mdat) — нужен отдельный разборщик `stbl` (`mp4_file.cc`), он же понадобится для `.mp4` по ссылке (этап 5).
- Тесты (`tools/ci/codec-tests.ps1`, вызывается из `installer-ci.ps1`): эталонные ролики делаются ffmpeg прямо в CI (`testsrc2` + `sine`, H.264 baseline/main/high, AAC-LC/HE-AAC, 720p/1080p, 30/60 fps, фрагменты `frag_keyframe+empty_moov` и CMAF по одному кадру). Проверка: `ffprobe` выходных WebM (число кадров, длительность ±1 кадр, монотонные pts, ключевые кадры там же, где IDR входа), декодирование `ffmpeg -v error -i out.video.webm -f null -` без ошибок, звук без разрывов (сумма длительностей = длительность входа ±20 мс).
- MF на раннере: проверить `Get-WindowsFeature Server-Media-Foundation`; если не установлен — `Install-WindowsFeature` (нужна перезагрузка → тогда декодирующие тесты помечаются `SKIP`, а запускаются у владельца).
- **Владельцу:** установить сборку, выполнить `rooted_codec_host --file любой.mp4 test` в папке с ROOTED, перетащить `test.video.webm` и `test.audio.webm` в ROOTED — видео и звук играют.

### Шаг 6. Процесс-хост — `codec_host_ipc.{h,cc}` (хост) и `codec_bridge.{h,cc}` (браузер)
- Запуск — как `rooted_module_host` (`module_host_main.cc`): браузер стартует хост при первой сессии, один хост на профиль, гасит через 60 с без сессий.
- **Урезанные права:** `CreateRestrictedToken` (`DISABLE_MAX_PRIVILEGE`) + low integrity (`S-1-16-4096` через `SetTokenInformation(TokenIntegrityLevel)`), `CreateProcessAsUserW`. Job Object: `JOB_OBJECT_LIMIT_PROCESS_MEMORY` (1,5 ГБ), `JOB_OBJECT_LIMIT_ACTIVE_PROCESS = 1` (запрет дочерних), `KILL_ON_JOB_CLOSE`, UI-ограничения (`JOB_OBJECT_UILIMIT_*`). Рабочая папка — временная, без доступа к профилю. Media Foundation и D3D11 под low integrity работают; AppContainer — позже.
- **Канал:** именованный канал `\\.\pipe\rooted-codec-<pid>-<случайные 128 бит>`, DACL только на текущего пользователя, `PIPE_REJECT_REMOTE_CLIENTS`, хост подключается один раз. Сообщения: `[u32 type][u32 session][u32 request_id][u32 length][payload]`; типы `INIT/APPEND/RESET/CLOSE` и ответы `OK/ERROR/SLOW`. Куски Twitch — 50 КБ–2 МБ, по каналу это быстро; общая память — только если замеры покажут нужду.
- В хосте: поток чтения канала + по рабочему потоку на сессию (видео и звук сессии — в одном потоке по очереди, чтобы не перемешать порядок ответов).
- В браузере: свой поток для канала (не UI и не IO CEF — они не должны ждать), ответы возвращаются через `CefPostTask(TID_UI, …)`.
- **Падение хоста:** все сессии получают `ERROR host-crashed`, прослойка отдаёт плееру `error` на текущем append (плееры сами перезагружают поток), следующий append открывает новую сессию в перезапущенном хосте. Больше 3 падений за минуту — кодеки выключаются до перезапуска браузера, в журнал `rooted.log` — причина.

### Шаг 7. Транспорт страница ↔ браузер — `codec_renderer.{h,cc}`
**Меняем подход из §3.2:** вместо `fetch('rooted-codec://…')` — нативная функция в V8. Причины: (1) CSP сайта (`connect-src`) может запретить fetch на чужую схему — у Twitch CSP есть; (2) не нужен CORS; (3) двоичные данные идут без лишних копий. Схема `rooted-codec://` остаётся запасным вариантом.
- В рендерере (`RootedApp::OnContextCreated`, рядом с `RootedPasswordManagerContextCreated`): только для главного и дочерних фреймов `http(s)`, только для сайтов из списка (§3.1) — создать скрытый объект `__rootedCodec` с функциями `init/append/reset/close` (`CefV8Handler`). Аргумент — `ArrayBuffer`/`TypedArray`: читаем через `GetArrayBufferData()`/`GetArrayBufferByteLength()` (есть в CEF 144).
- В браузер — `CefProcessMessage`; для кусков > 64 КБ — `CefSharedProcessMessageBuilder` (общая память, без копирования через IPC-строки). Каждый запрос получает `request_id`, функция возвращает `Promise` (`CefV8Value::CreatePromise`), ответ из браузера → `ResolvePromise` в своём контексте (`context->Enter()`), данные — `CefV8Value::CreateArrayBufferWithCopy`.
- Браузер (`UIClient::OnProcessMessageReceived`) проверяет: сообщение пришло от фрейма этой вкладки, сайт в списке, лимиты; передаёт в `codec_bridge`. Сессии привязаны к `browser id + frame id`, закрываются при навигации фрейма и закрытии вкладки (`OnBeforeClose`).
- Проверка: в DevTools на Twitch — `await __rootedCodec.selfTest()` (встроенный в хост крошечный H.264-ролик 2 с → WebM) возвращает `{ok:true, videoBytes:…, audioBytes:…}`.

### Шаг 8. Прослойка MSE — `app/ui-source/codec-shim.js`
- **Вставка до скриптов сайта:** текст прослойки вшивается при сборке в `app/src/codec_shim.generated.h` (`build.py`, как `password_agent.generated.h`) и выполняется в `OnContextCreated` через `context->Eval(...)` — это раньше любого скрипта страницы. `ExecuteJavaScript` по `OnLoadEnd` (как у модулей) не подходит: плеер успеет спросить о поддержке.
- Что делает (подробно — §3.1):
  1. Подменяет `MediaSource.isTypeSupported`, `ManagedMediaSource.isTypeSupported`, `mediaCapabilities.decodingInfo` (`supported:true, smooth:<по лимиту>, powerEfficient:false`) для `avc1/avc3/mp4a` — только если `__rootedCodec.available()` (хост есть, декодер Windows есть). `MediaSource.canConstructInDedicatedWorker = false`.
  2. `addSourceBuffer(type)`: для H.264/AAC создаёт **сразу** реальные `video/webm; codecs="vp9"` и/или `audio/webm; codecs="opus"` и возвращает виртуальный `SourceBuffer` (класс-наследник `EventTarget` с прототипом `SourceBuffer.prototype`, чтобы `instanceof` и `toString` совпадали).
  3. `appendBuffer(data)`: `updating=true` → `updatestart` → `__rootedCodec.append` → ответы по дорожкам → `append` в реальные буферы (ждать их `updateend`) → `update` → `updateend`. Очередь строго по одному, как в настоящем MSE.
  4. `buffered` = пересечение `buffered` реальных буферов; `remove(start,end)` — в оба; `timestampOffset`, `appendWindowStart/End`, `mode` — в оба + `reset` сессии; `abort()` — отмена текущего, `reset`; `changeType()` — новый init; `endOfStream` — `drain`.
  5. Ошибки хоста → `error` + `updateend` на виртуальном буфере (как реальный MSE при битом куске). `SLOW` от хоста → `decodingInfo` начинает отвечать `smooth:false` для текущего и более высоких качеств.
  6. Подмены не видны как «чужие»: `Function.prototype.toString` для подменённых функций возвращает `function isTypeSupported() { [native code] }`.
- Настройки: «Совместимость H.264/AAC» (вкл.) и список сайтов (`codecSites`, по умолчанию `twitch.tv`, `vkvideo.ru`, `vk.com`, `rutube.ru`, `ok.ru`) — `storage.cc` (разрешённые ключи), страница настроек (`pages.js`).
- Тесты: node-тест прослойки с моками `MediaSource`/`SourceBuffer` (порядок событий, `buffered`, `abort`, ошибки), Playwright-тест в Chromium с настоящим MSE и поддельным `__rootedCodec`, который отдаёт заранее готовые WebM.
- **Владельцу:** Twitch — эфир (обычный и низкая задержка), запись, клип; смена качества во время просмотра; перемотка записи; пауза 10 мин и продолжение; две вкладки Twitch одновременно; полноэкранный режим; громкость. Плюс YouTube — по-прежнему VP9/AV1 (в «Статистике для сисадминов»), без перекодирования.

### Как проверить (владелец, Windows)

1. CI: workflow сборки установщика на ветке `feature/media-codecs` — шаг `build` собирает `rooted_codec_host.exe` и запускает `tools/ci/codec-tests.ps1` (ffmpeg-ролики → `--file` → ffprobe).
2. Локально, из папки установки: `rooted_codec_host --selftest` → `{"ok":true,...}` (встроенный ролик 1 с H.264+AAC); `rooted_codec_host --file любой.mp4 test` → `test.video.webm` и `test.audio.webm` перетащить в ROOTED, должны играть.
3. Twitch (эфир и запись), смена качества, перемотка; в DevTools страницы `await __rootedCodec.selfTest()` → `{ok:true,...}`; `__rootedCodec.codecs` — что нашлось в Windows.
4. Журнал: `codec.log` в папке данных профиля (запуск хоста, падения, отказы по лимитам). Выключатель и список сайтов: Настройки → «Видео» → «Совместимость H.264/AAC» (после перезапуска ROOTED).

### Как реализовано (отклонения от плана)

- Транспорт — не схема `rooted-codec://`, а `CefProcessMessage` рендерер → браузер → именованный канал → хост (данные >64 КБ — через общую память). Странице виден только замороженный `__rootedCodec` {`available`, `codecs`, `selfTest`}; нативные функции живут в замыкании прослойки, временная глобальная переменная удаляется сразу после установки.
- Хост: `CreateProcessAsUserW` с урезанным токеном (`DISABLE_MAX_PRIVILEGE`) и низким уровнем целостности, Job (убивается вместе с браузером, 1 процесс, 1,5 ГБ, UI-ограничения), канал со случайным именем, DACL только для пользователя, без удалённых клиентов. Лимиты: 4 сессии и 16 запросов в очереди на вкладку, кусок ≤16 МБ, сайт сверяется по URL фрейма в браузере. Падение хоста → `host-crashed` всем ожидающим, прослойка заново открывает сессию и повторяет init-сегмент; больше 3 падений в минуту — функция выключается до перезапуска. Простой 60 с — хост останавливается.
- Ресемплер свой (Kaiser-sinc), без DSP MF и speexdsp. `AVLowLatencyMode` не включается. После дыры в выходе декодера следующий кадр — ключевой. Init-сегменты WebM создаются лениво, при смене разрешения — новый init.
- `timestampOffset`: дослить текущее (EOS) → сброс сессии → выставить на настоящих буферах. `abort()` и `changeType()` — сброс. `endOfStream()` хвост не досливает. `sourceBuffers` показывает настоящие VP9/Opus-буферы. Переполнение (`QuotaExceededError`) приходит событием `error`. Невосстановимая ошибка → `endOfStream('decode')`.
- MSE в воркере (`canConstructInDedicatedWorker`) прослойка выключает — риск для Twitch (IVS ищет воркер), проверяется вживую.
- Настройки применяются к новым процессам рендерера (надёжно — после перезапуска). Сборка без vcpkg — `rooted.exe` собирается как раньше, хуки отключены `ROOTED_HAS_CODEC_HOST`.

### После шага 8 (этапы 4–7 из §4)
- Совместимость: hls.js, dash.js, Shaka, Video.js, VK Видео, Rutube, OK; `sequence`-режим; несколько `SourceBuffer`; MSE в воркере (если сайт обходит `canConstructInDedicatedWorker` — вставка прослойки в контекст воркера на стороне рендерера).
- `.mp4` по ссылке: свой MSE-конвейер для `<video src>` и прямого открытия файла (Range-запросы, `mp4_file.cc` из шага 5), только потом `canPlayType('video/mp4')`.
- HEVC, AC-3/E-AC-3 — если декодер есть в Windows (`MFTEnumEx`), сведение 5.1 в стерео.
- Оптимизация: декодирование в D3D11, аппаратный кодировщик видеокарты (AV1/VP9 через MFT), «лёгкий режим» для эфиров через `MediaStreamTrackGenerator`.

### Риски, которые проверяем по ходу
- **Twitch держит MSE в воркере** (`amazon-ivs-wasmworker` из разведки). Если `canConstructInDedicatedWorker=false` его не убедит — нужна вставка в воркер (`OnContextCreated` для воркеров CEF не вызывает → через обёртку `Worker`/blob как запасной путь). Проверяется первым делом на шаге 8 (`tools/codec/codec-probe.js`, поле `worker`).
- **CPU на 1080p60:** VP9 realtime может не успевать → лимит 1080p30/720p60 по умолчанию (§3.5), аппаратный кодировщик — этап 7.
- **Задержка LL:** перекодирование добавляет 30–100 мс на кусок; если Twitch начнёт «догонять» эфир рывками — уменьшить `g_lag`/`cpu-used`, держать сессию непрерывной.
- **Декодера нет в Windows** (N-редакции, урезанные сборки) — прослойка не включается, поведение как сейчас.

