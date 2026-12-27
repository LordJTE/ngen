class_name NgenCamera
extends Camera3D
## Follows a car, and with C it moves into the driver's seat. Pick the Car, and it does the rest.

## The car to follow. Empty is the node that it is in.
@export var car: Node3D
@export_range(2.0, 20.0, 0.1, "suffix:m") var distance := 6.2
@export_range(0.5, 10.0, 0.1, "suffix:m") var height := 2.3
## Where the driver's eyes are, from the middle of the car.
@export var seat := Vector3(0, 1.12, 0.62)
## An action of your project's Input Map to change the view. Empty is C and the B button.
@export var view_action := &""

var inside := false
var heading := Vector3.BACK
var usual_fov := 65.0
var held := false


func _ready() -> void:
	top_level = true # It turns by itself, also inside the car.
	physics_interpolation_mode = Node.PHYSICS_INTERPOLATION_MODE_OFF
	usual_fov = fov
	if not car:
		car = get_parent() as Node3D
	if car:
		heading = car.global_basis.z


func _process(delta: float) -> void:
	if not car:
		return
	var down := Input.is_physical_key_pressed(KEY_C) or Input.is_joy_button_pressed(0, JOY_BUTTON_B)
	if view_action:
		down = Input.is_action_pressed(view_action)
	if down and not held:
		inside = not inside
		for engine in car.find_children("*", "NgenEngine", true, false):
			engine.in_cabin = 1.0 if inside else 0.0
	held = down
	var at := car.get_global_transform_interpolated()
	if inside:
		fov = usual_fov
		global_transform = Transform3D(at.basis.orthonormalized() * Basis(Vector3.UP, PI), at * seat)
		return
	# Looks where the car goes, so that a slide shows.
	var way := at.basis.z
	var velocity: Vector3 = car.linear_velocity if car is RigidBody3D else Vector3.ZERO
	var speed := velocity.dot(way)
	if speed > 4.0:
		way = way.lerp((velocity * Vector3(1, 0, 1)).normalized(), 0.45)
	way *= Vector3(1, 0, 1)
	if way.length() > 0.1:
		heading = heading.slerp(way.normalized(), 1.0 - exp(-delta * 5.0)).normalized()
	global_position = at.origin - heading * distance + Vector3.UP * height
	look_at(at.origin + Vector3.UP * 0.95)
	fov = lerpf(fov, usual_fov + clampf(speed * 0.3, 0.0, 22.0), 1.0 - exp(-delta * 4.0))
