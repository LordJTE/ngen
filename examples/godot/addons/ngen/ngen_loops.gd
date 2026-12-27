class_name NgenLoops
extends Node3D
## The sound of a car that is not simulated: loops that `ngen_cli --loops` made, bent to the revs. Costs next to
## nothing, so it is for all the cars around the player's.
##
## As a child of an NgenEngine it follows that one by itself: it takes its revs and gas, and is heard only while
## the engine is too far away to play live. Then it also takes the volume, distances and bus from there.

## Has files such as on_3000.wav and off_3000.wav in it.
@export_dir var folder := "":
	set(value):
		folder = value
		if is_node_ready():
			_load()
@export var rpm := 900.0
@export_range(0.0, 1.0) var throttle := 0.0
@export_range(-40.0, 12.0, 0.1, "suffix:dB") var volume_db := 0.0
@export var unit_size := 12.0
@export var bus := &"Master"

var _on: Array[AudioStreamPlayer3D] = []
var _off: Array[AudioStreamPlayer3D] = []
var _gas := 0.0
var _engine: AudioStreamPlayer3D # An NgenEngine to follow, or null.
var _share := 1.0


func _enter_tree() -> void:
	_engine = get_parent() as AudioStreamPlayer3D if get_parent().is_class("NgenEngine") else null
	_share = 1.0


func _ready() -> void:
	_load()


func _process(delta: float) -> void:
	if _engine:
		_follow()
	_gas = lerpf(_gas, throttle, 1.0 - exp(-delta * 14.0))
	_mix(_on, sin(_gas * PI / 2) * _share)
	_mix(_off, cos(_gas * PI / 2) * _share)


func _follow() -> void:
	rpm = _engine.rpm
	throttle = _engine.throttle
	volume_db = _engine.volume_db
	# Together they are always as loud.
	_share = sqrt(maxf(1.0 - _engine.live_loudness ** 2, 0.0))
	if _engine.max_distance > 0.0 and _engine.player_distance > _engine.max_distance:
		_share = 0.0
	for player in _on + _off:
		player.unit_size = _engine.unit_size
		player.max_distance = _engine.max_distance
		player.attenuation_model = _engine.attenuation_model
		player.bus = _engine.bus


func _load() -> void:
	for player in _on + _off:
		player.queue_free()
	_on.clear()
	_off.clear()
	var found := {}
	for file in DirAccess.get_files_at(folder):
		# In a finished game only the .import files are left in the list.
		found[file.trim_suffix(".import").trim_suffix(".remap")] = true
	for file: String in found:
		var parts := file.get_basename().split("_")
		if file.get_extension() != "wav" or parts.size() != 2 or parts[0] not in ["on", "off"]:
			continue
		var player := AudioStreamPlayer3D.new()
		var stream: AudioStreamWAV = load(folder.path_join(file)).duplicate()
		if stream.loop_mode == AudioStreamWAV.LOOP_DISABLED:
			stream.loop_mode = AudioStreamWAV.LOOP_FORWARD
			stream.loop_end = roundi(stream.get_length() * stream.mix_rate)
		player.stream = stream
		player.unit_size = unit_size
		player.bus = bus
		player.set_meta("rpm", parts[1].to_float())
		add_child(player)
		(_on if parts[0] == "on" else _off).append(player)
	for row: Array[AudioStreamPlayer3D] in [_on, _off]:
		row.sort_custom(func(a: Node, b: Node) -> bool: return a.get_meta("rpm") < b.get_meta("rpm"))
	if _on.is_empty() and _off.is_empty() and folder:
		push_warning("NgenLoops: there are no loops in " + folder)


## The two loops around these revs share the sound. The others rest, also a second one for the same revs.
func _mix(row: Array[AudioStreamPlayer3D], share: float) -> void:
	for i in row.size():
		var own: float = row[i].get_meta("rpm")
		var loud := 0.0
		if rpm <= own:
			var below: float = row[i - 1].get_meta("rpm") if i > 0 else -INF
			loud = 1.0 if i == 0 else clampf((rpm - below) / maxf(own - below, 0.001), 0.0, 1.0)
		else:
			var above: float = row[i + 1].get_meta("rpm") if i + 1 < row.size() else INF
			loud = 1.0 if i + 1 == row.size() else clampf((above - rpm) / maxf(above - own, 0.001), 0.0, 1.0)
		loud = sin(loud * PI / 2) * share
		# A standing engine is silent.
		loud *= clampf((rpm - 100.0) / 300.0, 0.0, 1.0)
		if loud < 0.01:
			row[i].stop()
			continue
		row[i].volume_db = volume_db + linear_to_db(loud)
		row[i].pitch_scale = clampf(rpm / own, 0.1, 4.0)
		if not row[i].playing:
			row[i].play(randf() * row[i].stream.get_length())
