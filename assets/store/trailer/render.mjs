// Renders trailer.html to video with headless Chrome and ffmpeg.
//
//   node render.mjs                     full video -> build/trailer/framebird-trailer-silent.mp4
//   node render.mjs --stills 3,8.5,20   PNG stills at those seconds -> build/trailer/still-<t>.png
//
// Needs `npm install` here once (puppeteer-core drives the installed Chrome or
// Edge; it doesn't download a browser) and ffmpeg on PATH.
import { spawn } from "node:child_process";
import { existsSync, mkdirSync, writeFileSync } from "node:fs";
import path from "node:path";
import { fileURLToPath, pathToFileURL } from "node:url";
import puppeteer from "puppeteer-core";

const FPS = 30;
const here = path.dirname(fileURLToPath(import.meta.url));
const outDir = path.resolve(here, "../../../build/trailer");
mkdirSync(outDir, { recursive: true });

const browserPath = [
  "C:/Program Files/Google/Chrome/Application/chrome.exe",
  "C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe",
  "C:/Program Files/Microsoft/Edge/Application/msedge.exe",
].find(existsSync);
if (!browserPath) throw new Error("Chrome or Edge is required.");

const browser = await puppeteer.launch({
  executablePath: browserPath,
  headless: true,
  args: ["--hide-scrollbars", "--force-color-profile=srgb", "--allow-file-access-from-files"],
  defaultViewport: { width: 1920, height: 1080, deviceScaleFactor: 1 },
});
const page = await browser.newPage();
await page.goto(pathToFileURL(path.join(here, "trailer.html")).href, { waitUntil: "load" });
await page.evaluate(() => Promise.all([...document.images].map((img) => img.decode())));
await page.evaluateHandle("document.fonts.ready");

const frameAt = async (t) => {
  await page.evaluate((time) => window.render(time), t);
  return page.screenshot({ type: "png", optimizeForSpeed: true });
};

const stillsArg = process.argv.indexOf("--stills");
if (stillsArg !== -1) {
  for (const t of process.argv[stillsArg + 1].split(",").map(Number)) {
    const file = path.join(outDir, `still-${t}.png`);
    writeFileSync(file, await frameAt(t));
    console.log(`wrote ${file}`);
  }
} else {
  const duration = await page.evaluate(() => window.DURATION);
  const frames = Math.round(duration * FPS);
  const output = path.join(outDir, "framebird-trailer-silent.mp4");
  const ffmpeg = spawn("ffmpeg", [
    "-y", "-loglevel", "error",
    "-f", "image2pipe", "-framerate", String(FPS), "-i", "-",
    "-c:v", "libx264", "-preset", "slow", "-crf", "16", "-pix_fmt", "yuv420p",
    "-movflags", "+faststart", output,
  ], { stdio: ["pipe", "inherit", "inherit"] });
  const done = new Promise((resolve, reject) =>
    ffmpeg.on("close", (code) => (code === 0 ? resolve() : reject(new Error(`ffmpeg exited with ${code}`)))));

  for (let i = 0; i < frames; i++) {
    const png = await frameAt(i / FPS);
    if (!ffmpeg.stdin.write(png)) {
      await new Promise((resolve) => ffmpeg.stdin.once("drain", resolve));
    }
    if (i % 150 === 0) console.log(`frame ${i}/${frames}`);
  }
  ffmpeg.stdin.end();
  await done;
  console.log(`wrote ${output}`);
}

await browser.close();
