extends Node3D
## Other cars that drive their rounds beside the airfield, as in an open world. Each has its own NgenEngine. The
## nearest ones play live, and the others only the loops in demo/loops, which cost next to nothing.

const PRESETS: Array[String] = ["dodge_charger_440", "mini_cooper_s", "mazda_rx7_fc", "porsche_944"]
const PAINTS: Array[Color] = [Color(0.75, 0.3, 0.04), Color(0.55, 0.03, 0.04), Color(0.85, 0.85, 0.82), Color(0.06, 0.3, 0.14)]
const CORNER := 25.0
const SLOW := 13.0
const FAST := 42.0

var road := Curve3D.new()
var straight := 0.0 # How far it is from the end of one bend to the start of the next.
var cars: Array[Dictionary] = []

@onready var player: Node3D = $"../Car"


func _ready() -> void:
	# Two long straights with half a circle at each end.
	road.bake_interval = 1.0
	for i in 34:
		var turn := PI * i / 16.0 if i < 17 else PI * (i - 1) / 16.0
		var middle := Vector3(55, 0, 260 if i < 17 else -80)
		road.add_point(middle + Vector3(-cos(turn), 0, sin(turn)) * CORNER)
	road.add_point(road.get_point_position(0))
	straight = 340.0
	for i in PRESETS.size():
		add_car(i)


func add_car(i: int) -> void:
	var car: VehicleBody3D = load("res://demo/car.tscn").instantiate()
	car.set_script(null) # Nobody steers it, it follows the road.
	car.freeze_mode = RigidBody3D.FREEZE_MODE_KINEMATIC
	car.freeze = true
	var body: MeshInstance3D = car.get_node("Body")
	var paint: StandardMaterial3D = body.get_surface_override_material(0).duplicate()
	paint.albedo_color = PAINTS[i]
	body.set_surface_override_material(0, paint)
	var engine: NgenEngine = car.get_node("NgenEngine")
	engine.preset = PRESETS[i]
	engine.live_sound = 1 # Near the player.
	engine.live_distance = 45.0
	engine.drives_vehicle = false
	engine.gear = 1
	var folder := "res://demo/loops/" + PRESETS[i]
	if DirAccess.dir_exists_absolute(folder):
		var loops := NgenLoops.new()
		loops.folder = folder
		engine.add_child(loops)
	add_child(car)
	cars.append({ body = car, engine = engine, at = road.get_baked_length() * i / PRESETS.size(), speed = SLOW })


func _physics_process(delta: float) -> void:
	for car in cars:
		drive(car, delta)


func drive(car: Dictionary, delta: float) -> void:
	var body: VehicleBody3D = car.body
	var engine: NgenEngine = car.engine
	# As fast as it can still brake for the next bend.
	var half := road.get_baked_length() / 2.0
	var from_bend := fposmod(car.at, half) - (half - straight)
	var wanted := SLOW
	if from_bend > 0.0:
		wanted = minf(FAST, sqrt(SLOW * SLOW + 2.0 * 6.0 * (straight - from_bend)))
	var ahead := body.to_local(player.global_position)
	if absf(ahead.x) < 2.5 and ahead.z > 0.0 and ahead.z < 8.0 + car.speed * car.speed / 14.0:
		wanted = 0.0
	engine.throttle = move_toward(engine.throttle, clampf((wanted - car.speed) * 0.5 + 0.15, 0.0, 1.0), delta * 6.0)
	car.speed = move_toward(car.speed, wanted, (8.0 if wanted < car.speed else 4.0 * engine.throttle) * delta)
	car.at = fposmod(car.at + car.speed * delta, road.get_baked_length())
	engine.speed = car.speed
	var here := road.sample_baked(car.at)
	var way := road.sample_baked(fposmod(car.at + 1.5, road.get_baked_length())) - here
	body.global_transform = Transform3D(Basis.looking_at(way, Vector3.UP, true), here + Vector3.UP * 0.03)


## The names of those that play live now.
func live() -> PackedStringArray:
	var names: PackedStringArray = []
	for car in cars:
		if car.engine.live_loudness > 0.5:
			names.append(NgenEngine.get_presets()[car.engine.preset])
	return names
