extends VehicleBody3D
## All that a car needs for an Ngen engine: hand the pedals to the node. It makes the sound and turns
## the driven wheels by itself.

@onready var engine: NgenEngine = $NgenEngine
@onready var flames: GPUParticles3D = $Flames

const BRAKE_FORCE := 32.0
const STEER := 0.55

var forwards := true
var hand_gear := 1


func _physics_process(delta: float) -> void:
	var up := Input.get_action_strength("gas")
	var down := Input.get_action_strength("brake")
	var slow := absf(engine.speed) < 1.5
	# With the automatic the brake pedal also reverses, as in most games.
	if engine.automatic:
		if slow and down > 0.1 and up < 0.1:
			forwards = false
		elif slow and up > 0.1:
			forwards = true
		engine.gear = 1 if forwards else -1
	else:
		engine.gear = hand_gear
	var backwards := engine.automatic and not forwards
	engine.throttle = down if backwards else up
	engine.brake = up if backwards else down
	engine.handbrake = Input.is_action_pressed("handbrake")
	engine.starter = Input.is_action_pressed("starter")
	brake = engine.brake * BRAKE_FORCE
	if slow and up + down < 0.05:
		brake = 6.0
	$BackLeft.brake = brake + (30.0 if engine.handbrake else 0.0)
	$BackRight.brake = $BackLeft.brake
	for wheel: VehicleWheel3D in [$BackLeft, $BackRight]:
		wheel.wheel_friction_slip = 1.3 if engine.handbrake else 3.0
	# Less steering at speed. The keys are only on or off, so it moves there smoothly.
	var wanted := Input.get_axis("right", "left") * STEER / (1.0 + absf(engine.speed) * 0.045)
	steering = move_toward(steering, wanted, delta * 1.8)
	flames.emitting = engine.exhaust_flash > 0.2


func _unhandled_input(event: InputEvent) -> void:
	if event.is_action_pressed("gear_up"):
		shift(1)
	elif event.is_action_pressed("gear_down"):
		shift(-1)
	elif event.is_action_pressed("automatic"):
		engine.automatic = not engine.automatic
		hand_gear = clampi(engine.current_gear, 1, 8)
	elif event.is_action_pressed("ignition"):
		engine.ignition = not engine.ignition
	elif event.is_action_pressed("reset"):
		global_transform = Transform3D(Basis(Vector3.UP, global_rotation.y), global_position + Vector3.UP)
		linear_velocity = Vector3.ZERO
		angular_velocity = Vector3.ZERO
		reset_physics_interpolation()


func shift(by: int) -> void:
	engine.automatic = false
	hand_gear = clampi(hand_gear + by, -1, engine.get_info().forward_gears)
