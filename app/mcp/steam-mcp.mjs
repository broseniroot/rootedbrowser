#!/usr/bin/env node
// ROOTED — Steam MCP server (no dependencies, Node 18+).
//
// Local client: library folders / appmanifest files, steam:// commands and
// closing ONLY processes whose executable lives inside a Steam game's install
// folder (never an arbitrary PID, never Steam itself).
// Steam Web API: STEAM_API_KEY + STEAM_ID.
// Account actions (comments, profile, privacy, trades, market, friends,
// wishlist): the user's steamcommunity.com / store.steampowered.com login
// from the ROOTED browser, passed by the browser as STEAM_COMMUNITY_COOKIE /
// STEAM_STORE_COOKIE. Nothing here asks for a password.
import { execFile } from "node:child_process";
import { existsSync, readFileSync, readdirSync, statfsSync } from "node:fs";
import path from "node:path";
import { randomBytes } from "node:crypto";

const PROTOCOL = "2025-06-18";
const out = (msg) => process.stdout.write(JSON.stringify(msg) + "\n");
const UA = "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/126.0 Safari/537.36 ROOTED";
const KEY = process.env.STEAM_API_KEY || "";
const COMMUNITY = "https://steamcommunity.com";
const STORE = "https://store.steampowered.com";

// ------------------------------------------------------------ helpers
const run = (file, args, timeout = 20000) => new Promise((resolve, reject) =>
  execFile(file, args, { windowsHide: true, timeout, maxBuffer: 32 * 1024 * 1024 }, (e, stdout, stderr) =>
    e && !stdout ? reject(new Error((stderr || e.message).toString().slice(0, 400))) : resolve(String(stdout))));
const ok = (data) => ({ content: [{ type: "text", text: typeof data === "string" ? data : JSON.stringify(data, null, 1) }] });
const need = (cond, msg) => { if (!cond) throw new Error(msg); };
const appIdOf = (a) => { const id = String(a.appId ?? a.appid ?? "").trim(); need(/^\d{1,10}$/.test(id), "Нужен числовой appId"); return id; };
const strip = (html) => String(html || "").replace(/<br\s*\/?>/gi, "\n").replace(/<[^>]+>/g, "").replace(/&quot;/g, '"').replace(/&#39;/g, "'").replace(/&amp;/g, "&").replace(/&lt;/g, "<").replace(/&gt;/g, ">").replace(/&nbsp;/g, " ").replace(/[ \t]+\n/g, "\n").trim();
const cache = new Map();
async function cached(key, ms, fn) { const hit = cache.get(key); if (hit && Date.now() - hit.at < ms) return hit.value; const value = await fn(); cache.set(key, { at: Date.now(), value }); return value; }

// ------------------------------------------------------------ VDF / manifests
function parseVdf(text) {
  const tokens = []; const re = /"((?:\\.|[^"\\])*)"|([{}])/g; let m;
  while ((m = re.exec(text))) tokens.push(m[2] ? { brace: m[2] } : { s: m[1].replace(/\\\\/g, "\\").replace(/\\"/g, '"') });
  let i = 0;
  const obj = () => { const o = {}; while (i < tokens.length) { const t = tokens[i++]; if (t.brace === "}") return o; const k = t.s; const v = tokens[i++]; if (!v) break; o[k] = v.brace === "{" ? obj() : v.s; } return o; };
  return obj();
}
async function steamPath() {
  return cached("steamPath", 60000, async () => {
    for (const key of ["HKCU\\Software\\Valve\\Steam", "HKLM\\SOFTWARE\\WOW6432Node\\Valve\\Steam"]) {
      try {
        const text = await run("reg", ["query", key, "/v", key.startsWith("HKCU") ? "SteamPath" : "InstallPath"]);
        const m = text.match(/REG_SZ\s+(.+)/); if (m && existsSync(m[1].trim())) return path.normalize(m[1].trim());
      } catch {}
    }
    for (const p of ["C:\\Program Files (x86)\\Steam", "C:\\Program Files\\Steam"]) if (existsSync(p)) return p;
    return "";
  });
}
async function libraries() {
  const root = await steamPath(); if (!root) return [];
  const file = path.join(root, "steamapps", "libraryfolders.vdf"); const libs = new Set([root]);
  try { const v = parseVdf(readFileSync(file, "utf8")); const lf = v.libraryfolders || v.LibraryFolders || {}; for (const k of Object.keys(lf)) { const e = lf[k]; const p = typeof e === "string" ? e : e && e.path; if (p && existsSync(p)) libs.add(path.normalize(p)); } } catch {}
  return [...libs];
}
const STATE = { 2: "нужно обновление", 4: "установлена", 6: "обновляется", 512: "обновление в очереди", 1024: "скачивается", 1026: "скачивается", 1028: "скачивается", 1030: "обновляется", 1542: "обновляется", 4: "установлена" };
function stateText(flags) {
  const f = Number(flags) || 0; if (f === 4) return "установлена";
  const parts = []; if (f & 2) parts.push("нужно обновление"); if (f & 1024) parts.push("скачивается"); if (f & 256) parts.push("обновляется"); if (f & 512) parts.push("в очереди"); if (f & 1048576) parts.push("на паузе"); if (f & 64) parts.push("проверка файлов");
  return parts.join(", ") || STATE[f] || "состояние " + f;
}
async function games() {
  const list = [];
  for (const lib of await libraries()) {
    const dir = path.join(lib, "steamapps"); let files = [];
    try { files = readdirSync(dir).filter((f) => /^appmanifest_\d+\.acf$/i.test(f)); } catch { continue; }
    for (const f of files) {
      try {
        const a = parseVdf(readFileSync(path.join(dir, f), "utf8")).AppState || {};
        const toDl = Number(a.BytesToDownload || 0), dl = Number(a.BytesDownloaded || 0);
        list.push({ appId: String(a.appid), name: a.name, installDir: path.join(dir, "common", a.installdir || ""), library: lib, sizeOnDisk: Number(a.SizeOnDisk || 0),
          state: stateText(a.StateFlags), stateFlags: Number(a.StateFlags || 0), needsUpdate: (Number(a.StateFlags) & 2) !== 0,
          download: toDl ? { downloaded: dl, total: toDl, percent: Math.round((dl / toDl) * 1000) / 10 } : null,
          lastUpdated: a.LastUpdated ? new Date(Number(a.LastUpdated) * 1000).toISOString() : null, buildId: a.buildid });
      } catch {}
    }
  }
  return list.sort((x, y) => String(x.name).localeCompare(String(y.name)));
}
async function gameById(appId) { const g = (await games()).find((x) => x.appId === appId); need(g, "Игра " + appId + " не установлена в библиотеках Steam"); return g; }
async function openSteam(url) { await run("cmd", ["/d", "/c", "start", "", url]).catch(() => run("explorer", [url])); return url; }

// ------------------------------------------------------------ processes (closing only Steam games)
async function processes() {
  const text = await run("powershell", ["-NoProfile", "-NonInteractive", "-Command",
    "Get-CimInstance Win32_Process | Select-Object ProcessId,ParentProcessId,Name,ExecutablePath | ConvertTo-Json -Compress"], 30000);
  const data = JSON.parse(text || "[]"); return Array.isArray(data) ? data : [data];
}
const norm = (p) => path.resolve(String(p || "")).toLowerCase().replace(/[\\/]+$/, "") + "\\";
const PROTECTED = new Set(["steam.exe", "steamwebhelper.exe", "steamservice.exe", "steamerrorreporter.exe", "explorer.exe", "rooted.exe"]);
async function runningGames(onlyAppId) {
  const installed = (await games()).filter((g) => g.installDir && path.basename(g.installDir));
  const procs = await processes(); const rows = [];
  for (const p of procs) {
    if (!p.ExecutablePath || PROTECTED.has(String(p.Name).toLowerCase())) continue;
    const exe = path.resolve(p.ExecutablePath).toLowerCase();
    for (const g of installed) {
      if (onlyAppId && g.appId !== onlyAppId) continue;
      const dir = norm(g.installDir);
      // Never the shared "common" folder itself: only a concrete game folder.
      if (!dir.includes("\\steamapps\\common\\") || dir.endsWith("\\steamapps\\common\\")) continue;
      if (exe.startsWith(dir)) rows.push({ appId: g.appId, game: g.name, pid: Number(p.ProcessId), name: p.Name, path: p.ExecutablePath, dir });
    }
  }
  return rows;
}
async function closeGame(a) {
  const appId = appIdOf(a); const rows = await runningGames(appId);
  if (!rows.length) return ok({ closed: [], message: "Процессы этой игры не найдены (закрываются только процессы из папки игры в steamapps\\common)." });
  const done = [];
  for (const r of rows) {
    // Re-check right before killing: the PID must still point into the game folder.
    const again = await run("powershell", ["-NoProfile", "-NonInteractive", "-Command", `(Get-CimInstance Win32_Process -Filter "ProcessId=${Number(r.pid)}").ExecutablePath`]).catch(() => "");
    if (!again.trim() || !path.resolve(again.trim()).toLowerCase().startsWith(r.dir)) { done.push({ pid: r.pid, skipped: "процесс сменился" }); continue; }
    const args = ["/PID", String(Number(r.pid))]; if (a.force) args.unshift("/F");
    try { await run("taskkill", args); done.push({ pid: r.pid, name: r.name, closed: true, forced: !!a.force }); }
    catch (e) { done.push({ pid: r.pid, name: r.name, closed: false, error: e.message, hint: a.force ? "" : "Повторите с force:true для принудительного завершения" }); }
  }
  return ok({ appId, game: rows[0].game, results: done });
}

// ------------------------------------------------------------ Web API
async function api(iface, method, version, params = {}) {
  need(KEY, "Не задан Steam Web API key (Настройки → MCP → Steam)");
  const u = new URL(`https://api.steampowered.com/${iface}/${method}/${version}/`);
  u.searchParams.set("key", KEY); u.searchParams.set("format", "json");
  for (const [k, v] of Object.entries(params)) if (v !== undefined && v !== null && v !== "") u.searchParams.set(k, String(v));
  const r = await fetch(u, { headers: { "User-Agent": UA } });
  if (r.status === 403) throw new Error("Steam Web API: доступ запрещён (неверный ключ или закрытый профиль)");
  if (!r.ok) throw new Error("Steam Web API HTTP " + r.status);
  return r.json();
}
function cookieValue(header, name) { const m = String(header || "").match(new RegExp("(?:^|;\\s*)" + name + "=([^;]*)")); return m ? decodeURIComponent(m[1]) : ""; }
const COOKIES = { community: process.env.STEAM_COMMUNITY_COOKIE || "", store: process.env.STEAM_STORE_COOKIE || "" };
function selfId() {
  if (process.env.STEAM_ID) return process.env.STEAM_ID;
  const secure = cookieValue(COOKIES.community, "steamLoginSecure") || cookieValue(COOKIES.store, "steamLoginSecure");
  const m = secure.match(/^(\d{17})/); return m ? m[1] : "";
}
const steamIdOf = (a) => { const id = String(a.steamId || selfId()); need(/^\d{17}$/.test(id), "Нужен SteamID64 (17 цифр): задайте в настройках или войдите в Steam в браузере ROOTED"); return id; };
function sessionFor(host) {
  const jar = host === "store" ? "store" : "community";
  let sid = cookieValue(COOKIES[jar], "sessionid");
  if (!sid) { sid = randomBytes(12).toString("hex"); COOKIES[jar] = (COOKIES[jar] ? COOKIES[jar] + "; " : "") + "sessionid=" + sid; }
  return sid;
}
function loggedIn(host = "community") { return !!cookieValue(COOKIES[host === "store" ? "store" : "community"], "steamLoginSecure"); }
const NOT_LOGGED = "Нет входа в Steam: откройте steamcommunity.com (и store.steampowered.com для магазина) в ROOTED, войдите в аккаунт, затем перезапустите сервер Steam в Настройки → MCP (или повторите вызов — сервер перезапустится).";
async function web(host, method, p, form, opts = {}) {
  const base = host === "store" ? STORE : COMMUNITY; const jar = host === "store" ? "store" : "community";
  need(String(p).startsWith("/") && !String(p).startsWith("//"), "path должен начинаться с /");
  if (opts.auth !== false && method === "POST") need(loggedIn(jar), NOT_LOGGED);
  const headers = { "User-Agent": UA, Cookie: COOKIES[jar], Referer: opts.referer || base + "/", Origin: base };
  let body;
  if (method === "POST") {
    const f = new URLSearchParams(); const sid = sessionFor(jar); headers.Cookie = COOKIES[jar];
    if (!form || !("sessionid" in form || "sessionID" in form)) f.set(opts.sessionKey || "sessionid", sid);
    for (const [k, v] of Object.entries(form || {})) f.set(k, typeof v === "object" ? JSON.stringify(v) : String(v));
    body = f; headers["Content-Type"] = "application/x-www-form-urlencoded; charset=UTF-8";
  }
  const r = await fetch(base + p, { method, headers, body, redirect: opts.redirect || "follow" });
  const text = await r.text(); let json = null; try { json = JSON.parse(text); } catch {}
  return { status: r.status, url: r.url, text, json, location: r.headers.get("location") };
}
const pick = (o, keys) => Object.fromEntries(keys.filter((k) => o && o[k] !== undefined).map((k) => [k, o[k]]));

// ------------------------------------------------------------ tool table
const R = { readOnlyHint: true }, Wr = { readOnlyHint: false, destructiveHint: false }, D = { readOnlyHint: false, destructiveHint: true };
const S = (props = {}, required = []) => ({ type: "object", properties: props, required });
const P = { appId: { type: "string", description: "Steam app ID" }, steamId: { type: "string", description: "SteamID64; по умолчанию ваш" } };
const TOOLS = [];
const tool = (name, description, schema, annotations, fn) => TOOLS.push({ name, description, inputSchema: schema, annotations, fn });

// local client
tool("steam_client_status", "Где установлен Steam, запущен ли клиент, библиотеки, наличие ключа и входа.", S(), R, async () => {
  const root = await steamPath(); let running = false;
  try { running = /steam\.exe/i.test(await run("tasklist", ["/FI", "IMAGENAME eq steam.exe", "/NH"])); } catch {}
  return ok({ steamPath: root || null, running, libraries: await libraries(), webApiKey: !!KEY, steamId: selfId() || null, communityLogin: loggedIn("community"), storeLogin: loggedIn("store") });
});
tool("steam_list_games", "Установленные игры: app ID, имя, папка, размер, состояние/обновление.", S({ query: { type: "string" } }), R, async (a) => {
  let list = await games(); if (a.query) { const q = String(a.query).toLowerCase(); list = list.filter((g) => String(g.name).toLowerCase().includes(q) || g.appId === a.query); }
  return ok({ count: list.length, games: list.map((g) => pick(g, ["appId", "name", "state", "sizeOnDisk", "needsUpdate", "installDir"])) });
});
tool("steam_game_status", "Статус установки игры: нужно ли обновление, прогресс скачивания, размер, сборка.", S({ appId: P.appId }, ["appId"]), R, async (a) => ok(await gameById(appIdOf(a))));
tool("steam_downloads", "Что сейчас скачивается/обновляется/стоит в очереди или на паузе.", S(), R, async () => ok((await games()).filter((g) => g.stateFlags !== 4)));
tool("steam_library_storage", "Занято/свободно в каждой библиотеке Steam и размер игр.", S(), R, async () => {
  const all = await games(); const rows = [];
  for (const lib of await libraries()) { let free = null, total = null; try { const s = statfsSync(lib); free = s.bavail * s.bsize; total = s.blocks * s.bsize; } catch {} const gs = all.filter((g) => g.library === lib); rows.push({ library: lib, freeBytes: free, totalBytes: total, gamesBytes: gs.reduce((n, g) => n + g.sizeOnDisk, 0), games: gs.length, largest: gs.sort((x, y) => y.sizeOnDisk - x.sizeOnDisk).slice(0, 10).map((g) => ({ appId: g.appId, name: g.name, bytes: g.sizeOnDisk })) }); }
  return ok(rows);
});
tool("steam_launch_game", "Запустить установленную игру через Steam.", S({ appId: P.appId }, ["appId"]), Wr, async (a) => ok({ opened: await openSteam("steam://rungameid/" + appIdOf(a)) }));
tool("steam_install_game", "Попросить Steam установить игру (Steam покажет окно установки).", S({ appId: P.appId }, ["appId"]), Wr, async (a) => ok({ opened: await openSteam("steam://install/" + appIdOf(a)) }));
tool("steam_uninstall_game", "Попросить Steam удалить игру (Steam сам спросит подтверждение).", S({ appId: P.appId }, ["appId"]), D, async (a) => ok({ opened: await openSteam("steam://uninstall/" + appIdOf(a)) }));
tool("steam_validate_game", "Проверить целостность файлов игры.", S({ appId: P.appId }, ["appId"]), Wr, async (a) => ok({ opened: await openSteam("steam://validate/" + appIdOf(a)) }));
tool("steam_open", "Открыть раздел клиента Steam: library, store, friends, downloads, settings, community, profile, inventory, market, wallet, activity, screenshots, game (страница игры в библиотеке), storepage (страница в магазине).",
  S({ target: { type: "string", enum: ["library", "store", "friends", "downloads", "settings", "community", "profile", "inventory", "market", "wallet", "activity", "screenshots", "game", "storepage"] }, appId: P.appId }, ["target"]), Wr, async (a) => {
    const id = a.appId ? appIdOf(a) : "";
    const map = { library: "steam://open/games", store: "steam://store", friends: "steam://open/friends", downloads: "steam://open/downloads", settings: "steam://open/settings", community: "steam://url/CommunityHome", profile: "steam://url/SteamIDMyProfile", inventory: "steam://openurl/https://steamcommunity.com/my/inventory", market: "steam://openurl/https://steamcommunity.com/market", wallet: "steam://openurl/https://store.steampowered.com/account/", activity: "steam://openurl/https://steamcommunity.com/my/home", screenshots: "steam://open/screenshots", game: "steam://nav/games/details/" + id, storepage: "steam://store/" + id };
    if ((a.target === "game" || a.target === "storepage")) need(id, "Нужен appId");
    return ok({ opened: await openSteam(map[a.target]) });
  });
tool("steam_running_games", "Какие игры Steam сейчас запущены (процессы из папок steamapps\\common).", S({ appId: P.appId }), R, async (a) => ok(await runningGames(a.appId ? appIdOf(a) : "")));
tool("steam_close_game", "Закрыть запущенную игру Steam. Завершаются ТОЛЬКО процессы, чей exe лежит в папке этой игры (steamapps\\common\\<игра>); Steam и чужие программы не трогаются. force:true — принудительно.",
  S({ appId: P.appId, force: { type: "boolean" } }, ["appId"]), D, closeGame);

// Web API
tool("steam_profile", "Профиль: имя, статус, уровень, страна, дата создания, текущая игра, баны.", S({ steamId: P.steamId }), R, async (a) => {
  const id = steamIdOf(a);
  const [s, lvl, bans] = await Promise.all([api("ISteamUser", "GetPlayerSummaries", "v2", { steamids: id }), api("IPlayerService", "GetSteamLevel", "v1", { steamid: id }).catch(() => null), api("ISteamUser", "GetPlayerBans", "v1", { steamids: id }).catch(() => null)]);
  const p = s.response?.players?.[0]; need(p, "Профиль не найден");
  return ok({ steamId: id, name: p.personaname, realName: p.realname, url: p.profileurl, avatar: p.avatarfull, state: ["offline", "online", "busy", "away", "snooze", "looking to trade", "looking to play"][p.personastate] || p.personastate, visibility: p.communityvisibilitystate === 3 ? "public" : "private", country: p.loccountrycode, created: p.timecreated ? new Date(p.timecreated * 1000).toISOString() : null, lastLogoff: p.lastlogoff ? new Date(p.lastlogoff * 1000).toISOString() : null, playing: p.gameextrainfo ? { name: p.gameextrainfo, appId: p.gameid } : null, level: lvl?.response?.player_level ?? null, bans: bans?.players?.[0] || null });
});
tool("steam_owned_games", "Вся библиотека: наигранные часы, последний запуск. sort: playtime|recent|name.", S({ steamId: P.steamId, sort: { type: "string", enum: ["playtime", "recent", "name"] }, limit: { type: "number" }, query: { type: "string" } }), R, async (a) => {
  const id = steamIdOf(a);
  const r = await cached("owned:" + id, 300000, () => api("IPlayerService", "GetOwnedGames", "v1", { steamid: id, include_appinfo: 1, include_played_free_games: 1 }));
  let g = (r.response?.games || []).map((x) => ({ appId: String(x.appid), name: x.name, hours: Math.round((x.playtime_forever / 60) * 10) / 10, hours2weeks: x.playtime_2weeks ? Math.round((x.playtime_2weeks / 60) * 10) / 10 : 0, lastPlayed: x.rtime_last_played ? new Date(x.rtime_last_played * 1000).toISOString() : null }));
  if (a.query) { const q = String(a.query).toLowerCase(); g = g.filter((x) => String(x.name).toLowerCase().includes(q)); }
  const sort = a.sort || "playtime"; g.sort(sort === "name" ? (x, y) => String(x.name).localeCompare(String(y.name)) : sort === "recent" ? (x, y) => String(y.lastPlayed).localeCompare(String(x.lastPlayed)) : (x, y) => y.hours - x.hours);
  return ok({ count: r.response?.game_count ?? g.length, games: g.slice(0, Math.min(Number(a.limit) || 200, 5000)) });
});
tool("steam_recently_played", "Недавние игры (за 2 недели).", S({ steamId: P.steamId }), R, async (a) => ok((await api("IPlayerService", "GetRecentlyPlayedGames", "v1", { steamid: steamIdOf(a) })).response?.games || []));
tool("steam_friends", "Список друзей с именами и статусом.", S({ steamId: P.steamId, limit: { type: "number" } }), R, async (a) => {
  const f = (await api("ISteamUser", "GetFriendList", "v1", { steamid: steamIdOf(a), relationship: "friend" })).friendslist?.friends || [];
  const ids = f.slice(0, Math.min(Number(a.limit) || 100, 500)).map((x) => x.steamid); const names = {};
  for (let i = 0; i < ids.length; i += 100) for (const p of (await api("ISteamUser", "GetPlayerSummaries", "v2", { steamids: ids.slice(i, i + 100).join(",") })).response?.players || []) names[p.steamid] = p;
  return ok(f.filter((x) => ids.includes(x.steamid)).map((x) => ({ steamId: x.steamid, name: names[x.steamid]?.personaname, state: names[x.steamid]?.personastate, playing: names[x.steamid]?.gameextrainfo || null, since: x.friend_since ? new Date(x.friend_since * 1000).toISOString() : null })));
});
tool("steam_achievements", "Достижения в игре: полученные/нет, названия, описания, даты.", S({ appId: P.appId, steamId: P.steamId, onlyLocked: { type: "boolean" } }, ["appId"]), R, async (a) => {
  const id = appIdOf(a), sid = steamIdOf(a);
  const [mine, schema] = await Promise.all([api("ISteamUserStats", "GetPlayerAchievements", "v1", { steamid: sid, appid: id, l: "russian" }), api("ISteamUserStats", "GetSchemaForGame", "v2", { appid: id, l: "russian" }).catch(() => null)]);
  const meta = Object.fromEntries((schema?.game?.availableGameStats?.achievements || []).map((x) => [x.name, x]));
  let list = (mine.playerstats?.achievements || []).map((x) => ({ id: x.apiname, name: meta[x.apiname]?.displayName || x.name || x.apiname, description: meta[x.apiname]?.description || x.description || "", achieved: !!x.achieved, unlocked: x.unlocktime ? new Date(x.unlocktime * 1000).toISOString() : null }));
  if (a.onlyLocked) list = list.filter((x) => !x.achieved);
  return ok({ game: mine.playerstats?.gameName, total: list.length, achieved: list.filter((x) => x.achieved).length, achievements: list });
});
tool("steam_game_stats", "Игровая статистика пользователя (если игра её публикует).", S({ appId: P.appId, steamId: P.steamId }, ["appId"]), R, async (a) => ok((await api("ISteamUserStats", "GetUserStatsForGame", "v2", { steamid: steamIdOf(a), appid: appIdOf(a) })).playerstats || {}));
tool("steam_badges", "Значки и опыт профиля.", S({ steamId: P.steamId }), R, async (a) => ok((await api("IPlayerService", "GetBadges", "v1", { steamid: steamIdOf(a) })).response || {}));
tool("steam_resolve_vanity", "Получить SteamID64 по короткому адресу профиля (steamcommunity.com/id/<имя>).", S({ vanity: { type: "string" } }, ["vanity"]), R, async (a) => ok((await api("ISteamUser", "ResolveVanityURL", "v1", { vanityurl: a.vanity })).response));
tool("steam_news", "Новости и патчноуты игры.", S({ appId: P.appId, count: { type: "number" } }, ["appId"]), R, async (a) => {
  const r = await fetch(`https://api.steampowered.com/ISteamNews/GetNewsForApp/v2/?appid=${appIdOf(a)}&count=${Math.min(Number(a.count) || 5, 20)}&maxlength=1500`, { headers: { "User-Agent": UA } });
  return ok(((await r.json()).appnews?.newsitems || []).map((n) => ({ title: n.title, url: n.url, date: new Date(n.date * 1000).toISOString(), author: n.author, text: strip(n.contents).slice(0, 1500) })));
});
tool("steam_wishlist", "Список желаемого.", S({ steamId: P.steamId }), R, async (a) => {
  const items = (await api("IWishlistService", "GetWishlist", "v1", { steamid: steamIdOf(a) })).response?.items || [];
  return ok(items.map((x) => ({ appId: String(x.appid), priority: x.priority, added: x.date_added ? new Date(x.date_added * 1000).toISOString() : null })));
});

// Store / market (public)
tool("steam_search_store", "Поиск по магазину Steam (узнать app ID, цену).", S({ query: { type: "string" }, cc: { type: "string", description: "Страна для цен, напр. ru, us" } }, ["query"]), R, async (a) => {
  const r = await fetch(`${STORE}/api/storesearch/?term=${encodeURIComponent(a.query)}&l=russian&cc=${encodeURIComponent(a.cc || "ru")}`, { headers: { "User-Agent": UA } });
  return ok(((await r.json()).items || []).map((x) => ({ appId: String(x.id), name: x.name, price: x.price ? { final: x.price.final / 100, initial: x.price.initial / 100, currency: x.price.currency } : "бесплатно/нет цены", metacritic: x.metascore || null })));
});
tool("steam_game_details", "Метаданные игры: описание, жанры, разработчик, дата выхода, Metacritic, цена, системные требования.", S({ appId: P.appId, cc: { type: "string" } }, ["appId"]), R, async (a) => {
  const id = appIdOf(a); const r = await fetch(`${STORE}/api/appdetails?appids=${id}&l=russian&cc=${encodeURIComponent(a.cc || "ru")}`, { headers: { "User-Agent": UA } });
  const d = (await r.json())[id]; need(d?.success, "Игра не найдена в магазине"); const x = d.data;
  return ok({ appId: id, name: x.name, type: x.type, free: x.is_free, short: strip(x.short_description), developers: x.developers, publishers: x.publishers, genres: (x.genres || []).map((g) => g.description), categories: (x.categories || []).map((c) => c.description), release: x.release_date, metacritic: x.metacritic || null, price: x.price_overview || null, platforms: x.platforms, requirements: strip(x.pc_requirements?.minimum).slice(0, 1500), website: x.website });
});
tool("steam_inventory", "Инвентарь (по умолчанию CS2: appId 730, contextId 2; TF2 440/2, Dota 2 570/2, Steam 753/6). Свой закрытый инвентарь — через вход в ROOTED.",
  S({ appId: P.appId, contextId: { type: "string" }, steamId: P.steamId, count: { type: "number" } }), R, async (a) => {
    const id = steamIdOf(a), app = a.appId ? appIdOf(a) : "730", ctx = String(a.contextId || (app === "753" ? "6" : "2"));
    const r = await web("community", "GET", `/inventory/${id}/${app}/${ctx}?l=russian&count=${Math.min(Number(a.count) || 2000, 5000)}`);
    need(r.json, r.status === 403 ? "Инвентарь закрыт: войдите в Steam в ROOTED или откройте инвентарь в настройках приватности" : "Steam вернул HTTP " + r.status);
    const desc = Object.fromEntries((r.json.descriptions || []).map((d) => [d.classid + "_" + d.instanceid, d]));
    return ok({ total: r.json.total_inventory_count, items: (r.json.assets || []).map((x) => { const d = desc[x.classid + "_" + x.instanceid] || {}; return { assetId: x.assetid, amount: Number(x.amount), name: d.market_name || d.name, marketHashName: d.market_hash_name, type: d.type, tradable: !!d.tradable, marketable: !!d.marketable }; }) });
  });
tool("steam_market_price", "Цена предмета на Торговой площадке.", S({ appId: P.appId, marketHashName: { type: "string" }, currency: { type: "number", description: "1 USD, 3 EUR, 5 RUB…" } }, ["appId", "marketHashName"]), R, async (a) => {
  const r = await web("community", "GET", `/market/priceoverview/?appid=${appIdOf(a)}&currency=${Number(a.currency) || 5}&market_hash_name=${encodeURIComponent(a.marketHashName)}`); return ok(r.json || { status: r.status });
});
tool("steam_market_search", "Поиск предметов на Торговой площадке.", S({ query: { type: "string" }, appId: P.appId, count: { type: "number" } }, ["query"]), R, async (a) => {
  const r = await web("community", "GET", `/market/search/render/?norender=1&query=${encodeURIComponent(a.query)}${a.appId ? "&appid=" + appIdOf(a) : ""}&count=${Math.min(Number(a.count) || 20, 100)}&l=russian`);
  return ok((r.json?.results || []).map((x) => ({ name: x.name, marketHashName: x.hash_name, appId: String(x.asset_description?.appid || ""), listings: x.sell_listings, price: x.sell_price_text })));
});

// Account (browser login)
tool("steam_session_status", "Есть ли вход в Steam (из браузера ROOTED) и чей это аккаунт.", S(), R, async () => {
  if (!loggedIn("community")) return ok({ loggedIn: false, message: NOT_LOGGED });
  const r = await web("community", "GET", "/my/", null, { redirect: "manual" });
  const where = r.location || r.url; return ok({ loggedIn: !/login/i.test(where || ""), steamId: selfId(), profile: where, store: loggedIn("store") });
});
tool("steam_comments", "Комментарии в профиле (свои или другого пользователя).", S({ steamId: P.steamId, count: { type: "number" }, start: { type: "number" } }), R, async (a) => {
  const id = steamIdOf(a); const r = await web("community", "GET", `/comment/Profile/render/${id}/-1/?start=${Number(a.start) || 0}&count=${Math.min(Number(a.count) || 20, 100)}`);
  need(r.json?.success, "Steam не отдал комментарии (профиль закрыт или нужен вход)");
  const html = r.json.comments_html || ""; const items = [];
  for (const block of html.split(/<div class="commentthread_comment /).slice(1)) {
    const cid = (block.match(/id="comment_(\d+)"/) || [])[1]; const author = strip((block.match(/class="hoverunderline commentthread_author_link"[^>]*>([\s\S]*?)<\/a>/) || [])[1]);
    const authorUrl = (block.match(/class="hoverunderline commentthread_author_link" href="([^"]+)"/) || [])[1]; const time = (block.match(/data-timestamp="(\d+)"/) || [])[1];
    const text = strip((block.match(/class="commentthread_comment_text"[^>]*>([\s\S]*?)<\/div>/) || [])[1]);
    items.push({ commentId: cid, author, authorUrl, date: time ? new Date(Number(time) * 1000).toISOString() : null, text });
  }
  return ok({ total: r.json.total_count, comments: items });
});
tool("steam_post_comment", "Оставить комментарий в профиле (своём или друга).", S({ steamId: P.steamId, text: { type: "string" } }, ["text"]), Wr, async (a) => {
  const id = steamIdOf(a); const r = await web("community", "POST", `/comment/Profile/post/${id}/-1/`, { comment: String(a.text).slice(0, 1000), count: 6, feature2: -1 });
  need(r.json?.success, "Steam отклонил комментарий: " + (r.json?.error || "HTTP " + r.status)); return ok({ posted: true });
});
tool("steam_delete_comment", "Удалить комментарий из профиля по commentId (см. steam_comments).", S({ steamId: P.steamId, commentId: { type: "string" } }, ["commentId"]), D, async (a) => {
  const id = steamIdOf(a); const r = await web("community", "POST", `/comment/Profile/delete/${id}/-1/`, { gidcomment: a.commentId, start: 0, count: 6, feature2: -1 });
  need(r.json?.success, "Не удалось удалить: " + (r.json?.error || "HTTP " + r.status)); return ok({ deleted: true });
});
async function editPage(kind) {
  const id = steamIdOf({}); const r = await web("community", "GET", `/profiles/${id}/edit/${kind}`);
  const raw = (r.text.match(/data-profile-edit="([^"]+)"/) || [])[1]; const privacy = (r.text.match(/data-privacysettings="([^"]+)"/) || [])[1];
  const dec = (s) => s ? JSON.parse(s.replace(/&quot;/g, '"').replace(/&amp;/g, "&").replace(/&lt;/g, "<").replace(/&gt;/g, ">")) : null;
  return { id, profile: dec(raw), privacy: dec(privacy) };
}
tool("steam_profile_settings", "Текущие настройки профиля (имя, реальное имя, описание, адрес, страна) и приватности.", S(), R, async () => {
  need(loggedIn(), NOT_LOGGED); const info = await editPage("info"), set = await editPage("settings");
  return ok({ profile: info.profile ? pick(info.profile, ["strPersonaName", "strRealName", "strSummary", "strCustomURL", "LocationData"]) : null, privacy: set.privacy });
});
tool("steam_edit_profile", "Изменить профиль: personaName, realName, summary (описание), customUrl, country/state/city (коды Steam). Не указанные поля сохраняются.",
  S({ personaName: { type: "string" }, realName: { type: "string" }, summary: { type: "string" }, customUrl: { type: "string" }, country: { type: "string" }, state: { type: "string" }, city: { type: "string" } }), Wr, async (a) => {
    need(loggedIn(), NOT_LOGGED); const { id, profile } = await editPage("info"); need(profile, "Не удалось прочитать текущий профиль");
    const loc = profile.LocationData || {};
    const form = { type: "profileSave", weblink_1_title: "", weblink_1_url: "", weblink_2_title: "", weblink_2_url: "", weblink_3_title: "", weblink_3_url: "",
      personaName: a.personaName ?? profile.strPersonaName ?? "", real_name: a.realName ?? profile.strRealName ?? "", summary: a.summary ?? strip(profile.strSummary ?? ""), customURL: a.customUrl ?? profile.strCustomURL ?? "",
      country: a.country ?? loc.locCountryCode ?? "", state: a.state ?? loc.locStateCode ?? "", city: a.city ?? loc.locCityCode ?? "", json: 1 };
    const r = await web("community", "POST", `/profiles/${id}/edit/`, { sessionID: sessionFor("community"), ...form }, { referer: `${COMMUNITY}/profiles/${id}/edit/info` });
    need(r.json?.success === 1 || r.json?.success === true, "Steam не сохранил профиль: " + (r.json?.errmsg || "HTTP " + r.status)); return ok({ saved: true });
  });
const LEVEL = { public: 3, friends: 2, private: 1 };
tool("steam_privacy", "Настройки приватности: profile, inventory, inventoryGifts, ownedGames, playtime, friendsList — public|friends|private; comments — public|friends|private.",
  S(Object.fromEntries(["profile", "inventory", "inventoryGifts", "ownedGames", "playtime", "friendsList", "comments"].map((k) => [k, { type: "string", enum: ["public", "friends", "private"] }]))), Wr, async (a) => {
    need(loggedIn(), NOT_LOGGED); const { id, privacy } = await editPage("settings"); need(privacy, "Не удалось прочитать текущие настройки приватности");
    const cur = privacy.PrivacySettings || {}; const set = (k, v) => (v ? LEVEL[v] : cur[k]);
    const next = { PrivacyProfile: set("PrivacyProfile", a.profile), PrivacyInventory: set("PrivacyInventory", a.inventory), PrivacyInventoryGifts: set("PrivacyInventoryGifts", a.inventoryGifts), PrivacyOwnedGames: set("PrivacyOwnedGames", a.ownedGames), PrivacyPlaytime: set("PrivacyPlaytime", a.playtime), PrivacyFriendsList: set("PrivacyFriendsList", a.friendsList) };
    const comment = a.comments ? { public: 1, friends: 0, private: 2 }[a.comments] : privacy.eCommentPermission;
    const r = await web("community", "POST", `/profiles/${id}/ajaxsetprivacy/`, { Privacy: JSON.stringify(next), eCommentPermission: comment });
    need(r.json?.success === 1 || r.json?.success === true, "Steam не сохранил приватность (HTTP " + r.status + ")"); return ok({ saved: true, privacy: next, comments: comment });
  });
tool("steam_trade_offers", "Обмены: входящие и исходящие предложения (нужен Web API key).", S({ activeOnly: { type: "boolean" }, historical: { type: "boolean" } }), R, async (a) => {
  const r = await api("IEconService", "GetTradeOffers", "v1", { get_sent_offers: 1, get_received_offers: 1, get_descriptions: 1, language: "russian", active_only: a.activeOnly === false ? 0 : 1, historical_only: a.historical ? 1 : 0 });
  const d = Object.fromEntries((r.response?.descriptions || []).map((x) => [x.classid + "_" + x.instanceid, x.market_name || x.name]));
  const map = (o) => ({ tradeOfferId: o.tradeofferid, partner: o.accountid_other, message: o.message, state: o.trade_offer_state, expires: o.expiration_time ? new Date(o.expiration_time * 1000).toISOString() : null, give: (o.items_to_give || []).map((i) => d[i.classid + "_" + i.instanceid] || i.assetid), receive: (o.items_to_receive || []).map((i) => d[i.classid + "_" + i.instanceid] || i.assetid) });
  return ok({ received: (r.response?.trade_offers_received || []).map(map), sent: (r.response?.trade_offers_sent || []).map(map), note: "state: 2 активно, 3 принято, 6 отменено, 7 отклонено, 9 ждёт подтверждения в мобильном Steam Guard" });
});
tool("steam_trade_respond", "Принять, отклонить или отменить предложение обмена. Принятие может потребовать подтверждения в мобильном Steam Guard.",
  S({ tradeOfferId: { type: "string" }, action: { type: "string", enum: ["accept", "decline", "cancel"] } }, ["tradeOfferId", "action"]), D, async (a) => {
    const offer = String(a.tradeOfferId); need(/^\d+$/.test(offer), "Некорректный tradeOfferId");
    if (a.action === "accept") {
      let partner = "";
      try { const o = await api("IEconService", "GetTradeOffer", "v1", { tradeofferid: offer }); const acc = o.response?.offer?.accountid_other; if (acc) partner = (BigInt(acc) + 76561197960265728n).toString(); } catch {}
      const r = await web("community", "POST", `/tradeoffer/${offer}/accept`, { serverid: 1, tradeofferid: offer, partner, captcha: "" }, { referer: `${COMMUNITY}/tradeoffer/${offer}/` });
      need(r.status === 200, "Steam отклонил принятие: " + (r.json?.strError || "HTTP " + r.status)); return ok({ accepted: true, needsMobileConfirmation: !!(r.json?.needs_mobile_confirmation || r.json?.needs_email_confirmation), raw: r.json });
    }
    const r = await web("community", "POST", `/tradeoffer/${offer}/${a.action}`, {}); need(r.status === 200, "Steam: HTTP " + r.status); return ok({ done: a.action });
  });
tool("steam_market_listings", "Мои лоты на Торговой площадке.", S(), R, async () => {
  need(loggedIn(), NOT_LOGGED); const r = await web("community", "GET", "/market/mylistings/render/?start=0&count=100&norender=1");
  return ok((r.json?.listings || []).map((x) => ({ listingId: x.listingid, name: x.asset?.market_name || x.asset?.name, price: x.converted_price ? x.converted_price / 100 : x.price / 100, fee: x.converted_fee ? x.converted_fee / 100 : x.fee / 100, created: x.time_created ? new Date(x.time_created * 1000).toISOString() : null })));
});
tool("steam_market_sell", "Выставить предмет из инвентаря на продажу. priceCents — сколько получите ВЫ (без комиссии) в минимальных единицах валюты. Обычно требует подтверждения в мобильном Steam Guard.",
  S({ appId: P.appId, contextId: { type: "string" }, assetId: { type: "string" }, priceCents: { type: "number" }, amount: { type: "number" } }, ["appId", "assetId", "priceCents"]), D, async (a) => {
    const app = appIdOf(a); const r = await web("community", "POST", "/market/sellitem/", { appid: app, contextid: String(a.contextId || (app === "753" ? "6" : "2")), assetid: String(a.assetId), amount: Number(a.amount) || 1, price: Math.round(Number(a.priceCents)) }, { referer: `${COMMUNITY}/profiles/${steamIdOf({})}/inventory/` });
    need(r.json?.success, "Steam не принял лот: " + (r.json?.message || "HTTP " + r.status)); return ok({ listed: true, needsConfirmation: !!(r.json.requires_confirmation || r.json.needs_mobile_confirmation) });
  });
tool("steam_market_cancel", "Снять лот с продажи.", S({ listingId: { type: "string" } }, ["listingId"]), D, async (a) => {
  const r = await web("community", "POST", `/market/removelisting/${encodeURIComponent(a.listingId)}`, {}); need(r.status === 200, "Steam: HTTP " + r.status); return ok({ removed: true });
});
tool("steam_friend", "Добавить в друзья, удалить из друзей, принять/отклонить заявку, заблокировать.", S({ steamId: { type: "string" }, action: { type: "string", enum: ["add", "remove", "accept", "ignore", "block", "unblock"] } }, ["steamId", "action"]), D, async (a) => {
  const id = String(a.steamId); need(/^\d{17}$/.test(id), "Нужен SteamID64");
  const r = a.action === "add" ? await web("community", "POST", "/actions/AddFriendAjax", { sessionID: sessionFor("community"), steamid: id, accept_invite: 0 })
    : a.action === "remove" ? await web("community", "POST", "/actions/RemoveFriendAjax", { sessionID: sessionFor("community"), steamid: id })
    : a.action === "accept" || a.action === "ignore" ? await web("community", "POST", `/profiles/${steamIdOf({})}/friends/action`, { sessionid: sessionFor("community"), steamid: steamIdOf({}), ajax: 1, action: a.action === "accept" ? "accept" : "ignore", "steamids[]": id })
    : await web("community", "POST", "/actions/BlockUserAjax", { sessionID: sessionFor("community"), steamid: id, block: a.action === "block" ? 1 : 0 });
  need(r.status === 200, "Steam: HTTP " + r.status); return ok({ done: a.action, response: r.json ?? strip(r.text).slice(0, 300) });
});
tool("steam_wishlist_edit", "Добавить игру в желаемое или убрать оттуда (нужен вход в магазин Steam в ROOTED).", S({ appId: P.appId, action: { type: "string", enum: ["add", "remove"] } }, ["appId", "action"]), Wr, async (a) => {
  need(loggedIn("store"), NOT_LOGGED); const r = await web("store", "POST", a.action === "add" ? "/api/addtowishlist" : "/api/removefromwishlist", { appid: appIdOf(a) });
  need(r.json?.success, "Steam: " + (r.json ? JSON.stringify(r.json) : "HTTP " + r.status)); return ok({ done: a.action });
});
tool("steam_follow_game", "Подписаться на игру или отписаться.", S({ appId: P.appId, unfollow: { type: "boolean" } }, ["appId"]), Wr, async (a) => {
  need(loggedIn("store"), NOT_LOGGED); const f = { appid: appIdOf(a) }; if (a.unfollow) f.unfollow = 1; const r = await web("store", "POST", "/explore/followgame/", f); need(r.status === 200, "Steam: HTTP " + r.status); return ok({ following: !a.unfollow });
});
tool("steam_community_request", "Любой другой запрос к steamcommunity.com или store.steampowered.com от вашего аккаунта (группы, скриншоты, руководства, отзывы, значки, настройки…). GET — чтение страницы/JSON, POST — действие (sessionid добавляется сам). Возвращает JSON или текст страницы без HTML.",
  S({ host: { type: "string", enum: ["community", "store"] }, method: { type: "string", enum: ["GET", "POST"] }, path: { type: "string", description: "Путь с /, напр. /my/groups/ или /actions/GroupInvite" }, form: { type: "object", additionalProperties: true }, maxChars: { type: "number" } }, ["path"]), D, async (a) => {
    const r = await web(a.host === "store" ? "store" : "community", a.method === "POST" ? "POST" : "GET", String(a.path), a.form || null);
    return ok({ status: r.status, url: r.url, json: r.json ?? undefined, text: r.json ? undefined : strip(r.text).replace(/\n{3,}/g, "\n\n").slice(0, Math.min(Number(a.maxChars) || 20000, 100000)) });
  });

tool("steam_refresh_cache", "Сбросить кэш (библиотека, пути), чтобы данные были свежими.", S(), R, async () => { cache.clear(); return ok({ cleared: true }); });

// ------------------------------------------------------------ MCP server
let inBuf = "";
process.stdin.setEncoding("utf8");
process.stdin.on("data", (chunk) => {
  inBuf += chunk; let nl;
  while ((nl = inBuf.indexOf("\n")) >= 0) { const line = inBuf.slice(0, nl).trim(); inBuf = inBuf.slice(nl + 1); if (line) handle(line); }
});
process.stdin.on("end", () => process.exit(0));
async function handle(line) {
  let msg; try { msg = JSON.parse(line); } catch { return; }
  if (msg.id === undefined) return;
  const reply = (result) => out({ jsonrpc: "2.0", id: msg.id, result });
  const fail = (code, message) => out({ jsonrpc: "2.0", id: msg.id, error: { code, message } });
  try {
    if (msg.method === "initialize") return reply({ protocolVersion: msg.params?.protocolVersion || PROTOCOL, capabilities: { tools: {} }, serverInfo: { name: "rooted-steam", version: "1.0.0" } });
    if (msg.method === "ping") return reply({});
    if (msg.method === "tools/list") return reply({ tools: TOOLS.map(({ fn, ...t }) => t) });
    if (msg.method === "tools/call") {
      const t = TOOLS.find((x) => x.name === msg.params?.name);
      if (!t) return reply({ content: [{ type: "text", text: "Неизвестный инструмент " + msg.params?.name }], isError: true });
      try { return reply(await t.fn(msg.params?.arguments || {})); }
      catch (e) { return reply({ content: [{ type: "text", text: "Ошибка: " + e.message }], isError: true }); }
    }
    fail(-32601, "Method not found");
  } catch (e) { fail(-32603, e.message); }
}
