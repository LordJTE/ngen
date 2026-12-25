// Uses the packed page like a person with a phone would, in a hidden Firefox.
//     node web_page_test.js <ngen.html> <folder for pictures> [blocked]     (needs puppeteer-core and firefox)
// With blocked it gets no workers, like in viewers that are strict about them.
const path = require('path');
const { pathToFileURL } = require('url');
const puppeteer = require(require.resolve('puppeteer-core', { paths: [process.cwd()] }));
const [page_path, shots] = process.argv.slice(2, 4).map(p => path.resolve(p));
const wait = ms => new Promise(done => setTimeout(done, ms));
let wrong = 0;
const check = (fine, what) => { console.log(fine ? 'ok   ' : 'WRONG', what); wrong += !fine; };
(async () => {
	const browser = await puppeteer.launch({ browser: 'firefox', executablePath: process.env.FIREFOX || '/usr/bin/firefox', headless: true,
		extraPrefsFirefox: { 'media.autoplay.default': 0, 'media.cubeb.backend': 'null' } });
	const page = await browser.newPage();
	page.on('pageerror', e => check(false, 'page error: ' + e.message));
	page.on('console', m => { if (m.type() == 'error') console.log('console:', m.text()); });
	await page.setViewport({ width: 390, height: 780, deviceScaleFactor: 2 });
	const blocked = process.argv[4] == 'blocked';
	if (blocked)
		await page.evaluateOnNewDocument(() => {
			window.Worker = class { constructor() { throw new DOMException('blocked', 'SecurityError'); } };
			if (window.AudioWorklet) AudioWorklet.prototype.addModule = () => Promise.reject(new Error('blocked'));
		});
	await page.goto(pathToFileURL(page_path).href);
	await page.waitForFunction(() => !document.getElementById('start').disabled, { timeout: 40000 });
	await page.screenshot({ path: shots + '/start.png' });
	check(await page.evaluate(() => window.ngen.in_page) == blocked, blocked ? 'runs in the page itself' : 'runs in a worker');
	await page.click('#start');
	await wait(1500);
	const look = i => page.evaluate(k => window.ngen.look[k], i);
	const middle = async id => { const b = await (await page.$(id)).boundingBox(); return [b.x + b.width / 2, b.y + 8]; };
	console.log('rate', await page.evaluate(() => [window.ngen.rate, window.ngen.speaker.state].join(' ')));
	check(await look(0) > 600 && await look(0) < 1200, `idles at ${await look(0)}`);
	await page.click('#up');
	await page.mouse.move(...await middle('#gas'));
	await page.mouse.down();
	// All the way, because the boost drops for a moment at each gear change.
	const boost = [];
	for (let i = 0; i < 35; i++) { await wait(100); boost.push([await look(13), +(await look(2)).toFixed(2)]); }
	console.log('gear and boost', boost.map(b => b.join(':')).join(' '));
	check(await look(14) > 10, `drives, ${(await look(14) * 3.6).toFixed(0)} km/h`);
	const most = Math.max(...boost.map(b => b[1]));
	check(most > 0.8 && most < 1.2, `builds its 1 bar of boost, ${most} bar`);
	await page.screenshot({ path: shots + '/drive.png' });
	await page.mouse.up();
	// Off the gas the car turns the engine: the dial shows 0, and the explanation what it really is.
	await page.mouse.move(...await middle('[data-tip=power]'));
	await wait(700);
	const tip = () => page.evaluate(() => { const t = document.getElementById('tip'); return t.hidden ? '' : t.textContent; });
	check(/^Engine braking -\d+ hp/.test(await tip()), `explains the power below zero: ${(await tip()).slice(0, 40)}`);
	await page.mouse.move(2, 2);
	await wait(100);
	check(await tip() == '', 'and stops when the mouse leaves');
	check(await page.evaluate(() => [...document.querySelectorAll('label[data-tip]')].every(l => l.querySelector('.what'))), 'all the sliders can be explained');
	await page.click('#tab-tune');
	const worn = () => page.evaluate(() => [theme.key, getComputedStyle(document.body).backgroundColor, JSON.parse(localStorage.getItem('ngen')).theme].join(' '));
	for (const [key, ground] of [['red', 'rgb(163, 35, 27)'], ['dark', 'rgb(22, 25, 28)']]) {
		await page.click(`#themes [data-key=${key}]`);
		check(await worn() == `${key} ${ground} ${key}`, `wears ${key} and remembers it`);
	}
	// Text on the panels has to be readable wherever the slider stands.
	const least = await page.evaluate(() => Math.min(...THEMES.flatMap(t => Array.from({ length: 101 }, (_, i) => { const p = with_panels(t, i / 100); return Math.min(...[[p.ink, p.face], [p.ink, p.field], [p.ink, p.steel], [p.ink, p.box], [p.soft, p.face]].map(c => apart(...c))); }))));
	check(least >= 4.5, `the panels stay readable from dark to light, ${least.toFixed(2)} : 1 at worst`);
	await page.click('#tab-engine');
	await wait(1200);
	const crank = () => page.evaluate(() => window.ngen.model && window.ngen.model.crank);
	const was = await crank();
	await wait(400);
	check(was !== false && was !== await crank(), 'the 3D engine turns');
	check(await page.evaluate(() => { const c = document.getElementById('parts3d'), g = c.getContext('webgl2'); return g.getError() == 0 && c.width > 300; }), 'and draws without errors');
	await page.screenshot({ path: shots + '/engine.png' });
	for (const how of ['cut', 'inside', 'whole']) {
		await page.click(`[data-how=${how}]`);
		await wait(400);
		check(await page.evaluate(how => window.ngen.model.eye.how == how && document.getElementById('parts3d').getContext('webgl2').getError() == 0, how), `shows the engine ${how}`);
		await page.screenshot({ path: `${shots}/engine_${how}.png` });
	}
	const hurt = (id, v) => page.evaluate((id, v) => { const s = document.getElementById(id); s.value = v; s.dispatchEvent(new Event('input')); }, id, v);
	// How many of the last bangs failed, over a second.
	const failed = async () => { let bad = 0, all = 0; for (let i = 0; i < 20; i++) { await wait(50); for (const b of await page.evaluate(() => [...window.ngen.look.slice(-window.ngen.look[16])])) { all++; bad += b < 0.5; } } return bad / all; };
	await page.click('#hurt');
	const usual = await failed();
	await hurt('misfire', 0.6);
	await hurt('condition', 0.3);
	await wait(300);
	const many = await failed();
	check(many > 0.4 && many > usual + 0.2, `misfires show: ${(100 * usual).toFixed(0)}% of the bangs failed before, ${(100 * many).toFixed(0)}% now`);
	check(await page.evaluate(() => window.ngen.model.health.condition) == 0.3, 'and so does the wear');
	await page.screenshot({ path: shots + '/damage.png' });
	await page.click('#repair');
	await wait(1000);
	check(await failed() < many - 0.2, 'until it is repaired');
	await page.click('#tab-dyno');
	await wait(400);
	await page.screenshot({ path: shots + '/dyno.png' });
	const peak = () => page.evaluate(() => Math.max(...window.ngen.points.map(p => p[2])));
	const standard = await peak();
	await page.click('#tab-tune');
	await page.evaluate(() => { const s = document.getElementById('part-boost'); s.value = 1.5; s.dispatchEvent(new Event('input')); s.dispatchEvent(new Event('change')); });
	await wait(300);
	const start = Date.now();
	await page.waitForFunction(() => !window.ngen.busy, { timeout: 60000 });
	check(await peak() > standard * 1.1, `more boost gives more power: ${standard.toFixed(0)} to ${(await peak()).toFixed(0)} hp, measured in ${((Date.now() - start) / 1000).toFixed(1)} s`);
	await page.screenshot({ path: shots + '/tune.png' });
	await page.click('#tab-dyno');
	await wait(300);
	await page.screenshot({ path: shots + '/dyno_tuned.png' });
	await page.click('#tab-drive');
	await page.select('#engine', 'red_bull_rb1');
	await wait(1500);
	check(await look(16) == 10 && await look(0) > 3000, `the V10 idles at ${await look(0)}`);
	await page.click('#auto');
	await page.click('#up');
	await wait(1500);
	check(await look(10) == 0, 'in first gear without gas it does not stall');
	await page.mouse.move(...await middle('#gas'));
	await page.mouse.down();
	await wait(2500);
	check(await look(14) > 5, `the V10 drives off in first gear, ${(await look(14) * 3.6).toFixed(0)} km/h`);
	await page.mouse.up();
	check(await page.evaluate(() => document.getElementById('sound').textContent) == 'Sound: realistic', 'starts with the realistic sound');
	check(await page.evaluate(() => !/gunkride/i.test(document.body.innerText + JSON.stringify(EXPLAIN))), 'nothing on the page is about Gunkride');
	for (const name of ['real recordings', 'realistic', 'real recordings']) {
		await page.click('#sound');
		await wait(1500);
		check(await page.evaluate(name => document.getElementById('warn').hidden && document.getElementById('sound').textContent.endsWith(': ' + name), name) && await look(0) > 1000, `goes on with the ${name} sound`);
	}
	await page.click('#tab-tune');
	await page.evaluate(() => { const s = document.getElementById('recordings'); s.value = 0.4; s.dispatchEvent(new Event('input', { bubbles: true })); });
	await wait(400);
	check(await page.evaluate(() => document.querySelector('label[for=recordings] b').textContent == '40%' && document.getElementById('warn').hidden) && await look(0) > 1000, 'mixes in less of the recordings');
	await page.select('#engine', 'own');
	await page.waitForFunction(() => window.ngen.look[16] == 4 && !window.ngen.busy, { timeout: 60000 });
	const small = await peak();
	check(small > 100 && await look(0) > 500, `an engine of one's own runs, ${small.toFixed(0)} hp`);
	await page.select('#plan-shape', 'v90');
	await page.select('#plan-cylinders', '8');
	await page.evaluate(() => { const s = document.getElementById('plan-bore_mm'); s.value = 101; s.dispatchEvent(new Event('input')); s.dispatchEvent(new Event('change')); });
	await wait(500);
	check(await look(16) == 4, 'changes wait for the BUILD button');
	await page.click('#build');
	const planned = Date.now();
	await page.waitForFunction(() => window.ngen.look[16] == 8, { timeout: 60000 });
	const plays = Date.now();
	await page.waitForFunction(() => !window.ngen.busy, { timeout: 60000 });
	check(await peak() > small * 1.6 && await look(0) > 400, `and as a big V8, ${(await peak()).toFixed(0)} hp, plays after ${((plays - planned) / 1000).toFixed(1)} s`);
	await page.click('#sounds');
	const asked = Date.now();
	await page.waitForFunction(() => document.querySelector('#packed a'), { timeout: 120000 });
	const zip = await page.evaluate(async () => {
		const link = document.querySelector('#packed a'), bytes = new Uint8Array(await (await fetch(link.href)).arrayBuffer());
		return { name: link.download, mb: bytes.length / 1e6, start: String.fromCharCode(...bytes.slice(0, 2)), on: window.ngen.look[0] };
	});
	check(/^ngen_.*v8.*\.zip$/.test(zip.name) && zip.start == 'PK' && zip.mb > 1.5 && zip.on > 400, `its sounds come as ${zip.name}, ${zip.mb.toFixed(1)} MB, after ${((Date.now() - asked) / 1000).toFixed(1)} s`);
	await page.evaluate(() => { document.getElementById('tune').scrollTop = 0; });
	await page.screenshot({ path: shots + '/build.png' });
	await page.click('#tab-engine');
	await wait(900);
	await page.screenshot({ path: shots + '/build_engine.png' });
	await page.click('#tab-tune');
	await page.select('#plan-shape', 'rotary');
	await page.click('#build');
	await page.waitForFunction(() => window.ngen.look[16] == 6 && !window.ngen.busy, { timeout: 60000 });
	check(await peak() > 100 && await look(0) > 500, `and a rotary of one's own runs, ${(await peak()).toFixed(0)} hp`);
	await page.select('#plan-shape', 'inline');
	await page.select('#plan-cylinders', '2');
	await page.select('#plan-strokes', '2');
	await page.click('#build');
	await page.waitForFunction(() => window.ngen.look[16] == 2 && !window.ngen.busy, { timeout: 60000 });
	check(await peak() > 20 && await look(0) > 500, `and a two stroke, ${(await peak()).toFixed(0)} hp`);
	await page.select('#plan-strokes', '4');
	await page.select('#plan-cylinders', '4');
	await page.select('#plan-breathing', 'roots');
	await page.click('#build');
	await page.waitForFunction(() => window.ngen.look[16] == 4 && !window.ngen.busy, { timeout: 60000 });
	check(await peak() > small * 1.15 && await look(0) > 500, `and one with a supercharger, ${(await peak()).toFixed(0)} hp`);
	await page.click('#key');
	await wait(3500);
	check(await look(10) == 1, 'the key stops it');
	await page.click('#key');
	await wait(3000);
	check(await look(10) == 0, 'and starts it again');
	for (const [w, h, name] of [[844, 390, 'wide'], [360, 640, 'small'], [1200, 800, 'desk']]) {
		await page.setViewport({ width: w, height: h, deviceScaleFactor: 1.5 });
		await wait(400);
		check(await page.evaluate(() => document.documentElement.scrollWidth <= innerWidth), `nothing sticks out at ${w} by ${h}`);
		await page.screenshot({ path: `${shots}/${name}.png` });
	}
	await browser.close();
	console.log(wrong ? wrong + ' wrong' : 'all fine');
	process.exit(wrong ? 1 : 0);
})().catch(e => { console.log('WRONG', e.message); process.exit(1); });
