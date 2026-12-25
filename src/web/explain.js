// Explains what the mouse rests on, or what a finger taps. Anything with data-tip="key" has words in
// src/explain.inc. `live(key)` may give other words and what the number is right now: [key, now].
function explainer(live) {
	const box = document.createElement('div');
	box.id = 'tip';
	box.setAttribute('role', 'tooltip');
	box.hidden = true;
	box.innerHTML = '<b></b> <i></i><p></p>';
	document.body.append(box);
	const [title, now, text] = box.children;
	let of = null, waits = 0, by_touch = false;
	const write = () => {
		const [key, value] = live(of.dataset.tip);
		const [name, words] = EXPLAIN[key] ?? EXPLAIN[of.dataset.tip];
		if (title.textContent != name) title.textContent = name;
		if (now.textContent != (value ?? '')) now.textContent = value ?? '';
		if (text.textContent == words) return;
		text.textContent = words;
		// Above what it explains, or below where there is no room.
		const at = of.getBoundingClientRect(), wide = box.offsetWidth, tall = box.offsetHeight, gap = 8;
		box.style.left = Math.max(gap, Math.min(innerWidth - wide - gap, at.left + at.width / 2 - wide / 2)) + 'px';
		const above = at.top - tall - gap, below = at.bottom + gap;
		box.style.top = Math.max(gap, above >= gap ? above : Math.min(below, innerHeight - tall - gap)) + 'px';
	};
	const hide = () => {
		clearTimeout(waits);
		of?.removeAttribute('aria-describedby');
		of = null;
		box.hidden = true;
	};
	const show = what => {
		hide();
		of = what;
		text.textContent = '';
		box.hidden = false;
		of.setAttribute('aria-describedby', 'tip');
		write();
	};
	const holder = e => e.target.closest?.('[data-tip]');
	document.addEventListener('pointerover', e => {
		const what = holder(e);
		if (e.pointerType != 'mouse' || e.buttons || what == of) return;
		hide();
		if (what) waits = setTimeout(show, 300, what);
	});
	document.addEventListener('pointerout', e => { if (e.pointerType == 'mouse' && !e.relatedTarget) hide(); });
	document.addEventListener('pointerdown', e => {
		by_touch = e.pointerType != 'mouse';
		// It stays while a pedal is pressed, so that one can watch what the number does.
		if (!e.target.closest('.pedal') && holder(e) != of) hide();
		if (e.target.matches('input,select')) hide();
	}, true);
	document.addEventListener('click', e => {
		const what = holder(e);
		// A slider or a list does its own work, and so does a button that isn't only there to explain.
		if (!what || e.target.closest('input,select,a') || (e.target.closest('button') && !what.classList.contains('spot'))) return;
		if (by_touch || !e.detail) {
			e.preventDefault(); // Or a label would hand the tap on to its slider.
			if (of == what) hide(); else show(what);
		}
	});
	document.addEventListener('focusin', e => { if (e.target.matches('.spot:focus-visible')) show(e.target); });
	document.addEventListener('focusout', e => { if (e.target == of) hide(); });
	document.addEventListener('keydown', e => { if (e.key == 'Escape') hide(); });
	document.addEventListener('scroll', hide, true);
	addEventListener('resize', hide);
	return { hide, follow: () => { if (!of) return; if (of.isConnected && of.offsetParent) write(); else hide(); } };
}
