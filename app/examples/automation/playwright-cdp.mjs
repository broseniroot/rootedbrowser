// Enable CDP at rooted://automation and restart ROOTED first.
// npm install playwright (or run in the ROOTED development sandbox).
import { chromium } from "playwright";

const port = Number(process.env.ROOTED_CDP_PORT || 9222);
const browser = await chromium.connectOverCDP(`http://127.0.0.1:${port}`);
const pages = browser.contexts().flatMap((context) => context.pages());
console.table(
  await Promise.all(pages.map(async (page, index) => ({
    index,
    title: await page.title().catch(() => ""),
    url: page.url().replace(/[?#].*$/, ""),
  }))),
);
// Do not call browser.close(): that may close the user's connected browser.
process.exit(0);
