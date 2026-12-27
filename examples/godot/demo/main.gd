extends Node3D
## A place to drive in: an evening on an airfield, with cones and ramps. All of it is made here, so
## the demo needs no other files.

@onready var car: VehicleBody3D = $Car
@onready var engine: NgenEngine = $Car/NgenEngine


func _ready() -> void:
	make_sky()
	make_ground()
	make_toys()
	var presets := NgenEngine.get_presets()
	for preset: String in presets:
		$Screen/Engines.add_item(presets[preset])
		$Screen/Engines.set_item_metadata(-1, preset)
		if preset == engine.preset:
			$Screen/Engines.select($Screen/Engines.item_count - 1)
	$Screen/Engines.item_selected.connect(func(i: int) -> void: use($Screen/Engines.get_item_metadata(i)))
	# Their numbers are those of the node's sound. It has 0 too, the sound of the game Gunkride.
	$Screen/Sounds.add_item("Realistic sound", 1)
	$Screen/Sounds.add_item("With real recordings", 2)
	$Screen/Sounds.select($Screen/Sounds.get_item_index(engine.sound))
	$Screen/Sounds.item_selected.connect(func(i: int) -> void:
		engine.sound = $Screen/Sounds.get_item_id(i)
		$Screen/Recordings.visible = engine.sound == 2)
	$Screen/Recordings.visible = engine.sound == 2
	$Screen/Recordings.value = engine.recordings
	$Screen/Recordings.value_changed.connect(func(share: float) -> void: engine.recordings = share)
	use(engine.preset)


func use(preset: String) -> void:
	engine.preset = preset
	var info := engine.get_info()
	# The body stays the size of a car, so the truck's engine has to do with 3 tonnes.
	car.mass = clampf(info.car_mass_kg, 650.0, 3000.0)
	$Screen/Info.text = "%.1f litres, %d cylinders\n%d hp at %d rpm, %d Nm at %d rpm" % [info.litres, info.cylinders, info.max_power_hp, info.max_power_rpm, info.max_torque_nm, info.max_torque_rpm]


func _process(_delta: float) -> void:
	var others: PackedStringArray = $Traffic.live()
	$Screen/Traffic.text = "Other cars that play live: %s" % (", ".join(others) if others else "none near you")


## The node drives, brakes, steers and shifts by itself, see Player Drives in the inspector. These two are extras.
func _unhandled_key_input(event: InputEvent) -> void:
	if not event.is_pressed() or event.is_echo():
		return
	if event.physical_keycode == KEY_I:
		engine.ignition = not engine.ignition
	elif event.physical_keycode == KEY_R:
		car.global_transform = Transform3D(Basis(Vector3.UP, car.global_rotation.y), car.global_position + Vector3.UP)
		car.linear_velocity = Vector3.ZERO
		car.angular_velocity = Vector3.ZERO
		car.reset_physics_interpolation()


func make_sky() -> void:
	var sky := ProceduralSkyMaterial.new()
	sky.sky_top_color = Color(0.16, 0.27, 0.5)
	sky.sky_horizon_color = Color(0.95, 0.66, 0.45)
	sky.ground_horizon_color = Color(0.75, 0.55, 0.42)
	sky.ground_bottom_color = Color(0.2, 0.18, 0.18)
	var around := WorldEnvironment.new()
	around.environment = Environment.new()
	around.environment.background_mode = Environment.BG_SKY
	around.environment.sky = Sky.new()
	around.environment.sky.sky_material = sky
	around.environment.tonemap_mode = Environment.TONE_MAPPER_FILMIC
	around.environment.glow_enabled = true
	around.environment.fog_enabled = true
	around.environment.fog_light_color = Color(0.85, 0.66, 0.52)
	around.environment.fog_density = 0.0015
	around.environment.fog_sky_affect = 0.15
	around.environment.ssao_enabled = true
	add_child(around)
	var sun := DirectionalLight3D.new()
	sun.rotation_degrees = Vector3(-24, 145, 0)
	sun.light_color = Color(1, 0.84, 0.66)
	sun.light_energy = 1.5
	sun.shadow_enabled = true
	sun.directional_shadow_max_distance = 90
	add_child(sun)


func make_ground() -> void:
	var grain := NoiseTexture2D.new()
	grain.noise = FastNoiseLite.new()
	grain.noise.frequency = 0.25
	grain.seamless = true
	var ramp := Gradient.new()
	ramp.colors = [Color(0.2, 0.2, 0.21), Color(0.3, 0.29, 0.29)]
	grain.color_ramp = ramp
	var tarmac := StandardMaterial3D.new()
	tarmac.albedo_texture = grain
	tarmac.uv1_scale = Vector3(260, 260, 1)
	tarmac.roughness = 0.9
	var plane := PlaneMesh.new()
	plane.size = Vector2(2000, 2000)
	plane.material = tarmac
	var ground := StaticBody3D.new()
	var look := MeshInstance3D.new()
	look.mesh = plane
	ground.add_child(look)
	var shape := CollisionShape3D.new()
	shape.shape = WorldBoundaryShape3D.new()
	ground.add_child(shape)
	add_child(ground)
	# White lines show how fast it goes.
	var paint := StandardMaterial3D.new()
	paint.albedo_color = Color(0.85, 0.85, 0.82)
	var line := PlaneMesh.new()
	line.size = Vector2(0.35, 6)
	line.material = paint
	var lines := MultiMesh.new()
	lines.transform_format = MultiMesh.TRANSFORM_3D
	lines.mesh = line
	lines.instance_count = 3 * 130
	for i in lines.instance_count:
		lines.set_instance_transform(i, Transform3D(Basis(), Vector3((i % 3 - 1) * 9.0, 0.012, (i / 3 - 25) * 14.0)))
	var painted := MultiMeshInstance3D.new()
	painted.multimesh = lines
	add_child(painted)


func make_toys() -> void:
	var orange := StandardMaterial3D.new()
	orange.albedo_color = Color(1, 0.35, 0.05)
	var cone := CylinderMesh.new()
	cone.top_radius = 0.04
	cone.bottom_radius = 0.22
	cone.height = 0.7
	cone.material = orange
	var cone_shape := CylinderShape3D.new()
	cone_shape.radius = 0.18
	cone_shape.height = 0.7
	for i in 24:
		var body := RigidBody3D.new()
		body.mass = 2.0
		var look := MeshInstance3D.new()
		look.mesh = cone
		var shape := CollisionShape3D.new()
		shape.shape = cone_shape
		body.add_child(look)
		body.add_child(shape)
		# A slalom, and a circle to slide around.
		body.position = Vector3(18, 0.36, 20 + i * 16) if i < 12 else Vector3(-45, 0.36, 40) + Vector3(9, 0, 0).rotated(Vector3.UP, i * TAU / 12)
		add_child(body)
	var concrete := StandardMaterial3D.new()
	concrete.albedo_color = Color(0.55, 0.54, 0.52)
	for i in 3:
		var wedge := PrismMesh.new()
		wedge.left_to_right = 1.0
		wedge.size = Vector3(9, 0.9 + 0.5 * i, 6)
		wedge.material = concrete
		var ramp := StaticBody3D.new()
		var look := MeshInstance3D.new()
		look.mesh = wedge
		var shape := CollisionShape3D.new()
		shape.shape = wedge.create_convex_shape()
		ramp.add_child(look)
		ramp.add_child(shape)
		ramp.position = Vector3(-18, wedge.size.y / 2, 60 + i * 70)
		ramp.rotation.y = -PI / 2
		add_child(ramp)
