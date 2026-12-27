class_name NgenGauge
extends Control
## A rev counter with the gear, the speed and the boost. Put it on the screen and pick an Engine: it finds out the rest.

## The NgenEngine that it shows.
@export var engine: NgenEngine
var most := 8000.0
var redline := 7000.0
var boosted := false
var needle := 0.0
var wait := 0.0


func _process(delta: float) -> void:
	wait -= delta
	if engine and wait <= 0.0: # Another engine may have come in.
		wait = 0.5
		var info := engine.get_info()
		if info:
			redline = info.redline_rpm
			boosted = info.max_boost_bar > 0
			most = ceilf(redline * 1.12 / 1000.0) * 1000.0
	if engine:
		needle = lerpf(needle, engine.rpm, 1.0 - exp(-delta * 25.0))
	queue_redraw()


func angle(rpm: float) -> float:
	return deg_to_rad(135.0 + 270.0 * clampf(rpm / most, 0.0, 1.0))


func _draw() -> void:
	if not engine:
		return
	var middle := size / 2
	var r := minf(size.x, size.y) / 2
	var font := get_theme_default_font()
	draw_circle(middle, r, Color(0.04, 0.045, 0.055, 0.82), true, -1.0, true)
	draw_arc(middle, r - 9, angle(redline), angle(most), 40, Color(0.9, 0.12, 0.1), 9, true)
	var step := 1000.0 if most <= 11000.0 else 2000.0
	for i in int(most / step) + 1:
		var way := Vector2.from_angle(angle(i * step))
		draw_line(middle + way * (r - 20), middle + way * (r - 5), Color.WHITE, 3, true)
		text(font, middle + way * (r - 36), str(int(i * step / 1000)), 18, Color.WHITE)
	var to := Vector2.from_angle(angle(needle))
	draw_line(middle - to * 16, middle + to * (r - 22), Color(1, 0.25, 0.15), 5, true)
	draw_circle(middle, 9, Color(0.9, 0.9, 0.9), true, -1.0, true)
	var gear := engine.current_gear
	text(font, middle + Vector2(0, r * 0.38), "R" if gear < 0 else "N" if gear == 0 else str(gear), 40, Color.WHITE)
	text(font, middle + Vector2(0, r * 0.68), "%d km/h" % roundi(absf(engine.speed) * 3.6), 20, Color(0.85, 0.87, 0.9))
	if boosted:
		text(font, middle - Vector2(0, r * 0.36), "%.1f bar" % engine.boost, 17, Color(0.55, 0.8, 1))
	if engine.stalled:
		text(font, middle - Vector2(0, r * 0.18), "gas starts it" if engine.player_drives else "stalled", 17, Color(1, 0.7, 0.2))


func text(font: Font, at: Vector2, what: String, big: int, colour: Color) -> void:
	var wide := font.get_string_size(what, HORIZONTAL_ALIGNMENT_LEFT, -1, big)
	draw_string(font, at + Vector2(-wide.x / 2, big * 0.35), what, HORIZONTAL_ALIGNMENT_LEFT, -1, big, colour)
