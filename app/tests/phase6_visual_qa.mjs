#!/usr/bin/env node
const { chromium } = await import(process.env.PLAYWRIGHT_MODULE || "playwright");
import { mkdir, readFile, writeFile } from "node:fs/promises";
import { pathToFileURL, fileURLToPath } from "node:url";
import path from "node:path";

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "..");
const output = process.env.ROOTED_TEST_OUTPUT || path.join(root,"verification","phase6-visual");
const catalog = JSON.parse(await readFile(path.join(root,"api/rooted-api.catalog.json"),"utf8"));
await mkdir(output, { recursive: true });
const base = pathToFileURL(path.join(root, "preview.html")).href;
const passed = [], failed = [], runtimeErrors = [];
const check = (ok, label) => (ok ? passed : failed).push(label);
const browser = await chromium.launch({headless:true, ...(process.env.CHROMIUM_PATH ? {executablePath:process.env.CHROMIUM_PATH} : {}), args:["--no-sandbox","--disable-dev-shm-usage","--allow-file-access-from-files"]});

async function openPreview(name, viewport, suffix) {
  const page = await browser.newPage({viewport:viewport, deviceScaleFactor:1});
  if (name === "automation") await page.addInitScript(() => localStorage.setItem("rooted.locale.v1", "ru-RU"));
  page.setDefaultTimeout(10000);
  page.on("pageerror", error => runtimeErrors.push(`${name}/${suffix}: ${error.message}`));
  await page.goto(`${base}?page=${name}`, {waitUntil:"load"});
  await page.waitForFunction(expected => document.querySelector("#contentFrame")?.contentDocument?.body?.dataset?.page===expected, name);
  const frame = await page.locator("#contentFrame").contentFrame();
  await page.locator("#aiFrame").evaluate(node => node.hidden=true);
  await frame.locator("body").waitFor({state:"visible"});
  await page.waitForTimeout(350);
  check(await page.evaluate(()=>document.documentElement.scrollWidth<=document.documentElement.clientWidth+1), `${name}/${suffix}: outer viewport has no horizontal overflow`);
  check(await frame.locator("html").evaluate(node=>node.scrollWidth<=node.clientWidth+1), `${name}/${suffix}: content has no horizontal overflow`);
  await page.screenshot({path:path.join(output,`${name}-${suffix}.png`)});
  return {page,frame};
}

try {
  for (const [suffix,viewport] of [["desktop",{width:1440,height:1000}],["mobile",{width:390,height:844}]]) {
    const {page,frame}=await openPreview("automation",viewport,suffix);
    check((await frame.locator("#automationEndpoint").textContent())==="ws://127.0.0.1:19377",`automation/${suffix}: endpoint rendered`);
    check((await frame.locator("#catalogCount").textContent())?.includes(`${catalog.methods.length} методов · ${catalog.events.length} событий`),`automation/${suffix}: catalog count rendered`);
    check(await frame.locator("#consoleSend").isDisabled(),`automation/${suffix}: console Send starts disabled`);
    check((await frame.locator("#tokenValue").getAttribute("type"))==="password",`automation/${suffix}: token starts hidden`);
    await frame.locator("#showAutomationExample").click();
    const example=await frame.locator("#automationExample").textContent();
    check(example.includes("<TOKEN_ИЗ_ROOTED>")&&!example.includes("PREVIEW_TOKEN"),`automation/${suffix}: example does not reveal token`);
    await page.close();
  }
  for (const [suffix,viewport] of [["desktop",{width:1440,height:1000}],["mobile",{width:390,height:844}]]) {
    const {page,frame}=await openPreview("modules",viewport,suffix);
    check((await frame.locator(".module-card").count())===3,`modules/${suffix}: three demo module states render`);
    check((await frame.locator(".module-setting").count())===5,`modules/${suffix}: five setting types render`);
    check((await frame.locator("#moduleCount").textContent())==="3",`modules/${suffix}: module count rendered`);
    check((await frame.locator("#moduleLog").textContent())?.includes("module host connected"),`modules/${suffix}: host log rendered`);
    await page.close();
  }
  for (const [suffix,viewport] of [["desktop",{width:1440,height:1000}],["mobile",{width:390,height:844}]]) {
    const {page,frame}=await openPreview("settings",viewport,suffix);
    check(await frame.locator("#s-main").isVisible() && await frame.locator("#s-ai").isHidden(),
      `settings/${suffix}: starts on the main category`);
    await frame.locator('[data-snav="s-ai"]:visible').first().click();
    await frame.locator("#moduleSettingsRoot").waitFor({state:"visible"});
    check(!(await frame.locator("#moduleSettingsRoot").isHidden()),`settings/${suffix}: module settings section visible`);
    check((await frame.locator(".settings-module-card").count())===1,`settings/${suffix}: namespaced module card rendered`);
    check((await frame.locator(".settings-module-card .module-setting").count())===5,`settings/${suffix}: all controls rendered`);
    check((await frame.locator(".settings-module-card .module-setting:visible").count())===5,
      `settings/${suffix}: all module controls visible after navigation`);
    await page.screenshot({path:path.join(output,`settings-ai-${suffix}.png`)});
    await page.close();
  }
  const page=await browser.newPage({viewport:{width:1440,height:1000}});
  page.setDefaultTimeout(10000);
  page.on("pageerror",error=>runtimeErrors.push(`ai: ${error.message}`));
  await page.goto(`${base}?page=automation`,{waitUntil:"load"});
  const ai=await page.locator("#aiFrame").contentFrame();
  await ai.locator("#attachMenuToggle").click();
  await ai.locator("#skillsOpen").waitFor({state:"visible"});
  await ai.locator("#skillsOpen").click();
  await ai.locator(".skill-choice").first().waitFor({state:"visible"});
  check((await ai.locator(".skill-choice").count())===2,"AI: generated skills menu renders bounded skills");
  await page.screenshot({path:path.join(output,"ai-skills-desktop.png")});
  await ai.locator("#prompt").click();
  await ai.locator("#aiMenuToggle").click();
  await ai.locator("#agentOptions").click();
  await ai.locator("#agentSettings[open]").waitFor({state:"visible"});
  check(!(await ai.locator("#subagentsEnabled").isChecked()),"AI: subagents are disabled by default");
  const steps=ai.locator("#subagentSteps");
  check(await steps.inputValue()==="150","AI: subagent step cap defaults to 150");
  check(await steps.getAttribute("min")==="1" && await steps.getAttribute("max")==="500","AI: allowed range 1–500");
  await page.screenshot({path:path.join(output,"ai-subagents-desktop.png")});
  for (const value of ["","0","1","150","500","501"]) {
    await steps.fill(value);
    check(await steps.evaluate(n=>n.checkValidity())===["1","150","500"].includes(value),
      "AI: step field validity for "+JSON.stringify(value));
  }
  await steps.fill("500");
  await ai.locator("#agentSettingsForm button[type=submit]").click();
  await ai.locator("#agentSettings").waitFor({state:"hidden"});
  await page.reload();
  await ai.locator("#aiMenuToggle").click();
  await ai.locator("#agentOptions").click();
  await steps.waitFor({state:"visible"});
  check(await steps.inputValue()==="500","AI: saved step cap restored after reload");
  check(!(await ai.locator("#subagentsEnabled").isChecked()),"AI: saving the cap does not enable subagents");
  await page.close();
  check(runtimeErrors.length===0,`preview has no uncaught runtime errors${runtimeErrors.length?`: ${runtimeErrors.join(" | ")}`:""}`);
} finally { await browser.close(); }
const report={passed:passed.length,failed:failed.length,failures:failed,runtimeErrors};
await writeFile(path.join(output,"report.json"),JSON.stringify(report,null,2)+"\n");
console.log(`Phase 6 visual QA: ${passed.length} passed, ${failed.length} failed`);
for(const failure of failed)console.log("FAIL:",failure);
if(failed.length)process.exit(1);
