# Physics and path finding

`RigidBody` (motion Dynamic, Kinematic = moved by code or a cutscene and pushes others, Static) + `Collider` (Auto takes the model: hull for moving, mesh for fixed things). `mass=0` computes it from the volume. `sensor=true` is a trigger that calls `onCollision`. `Collider.layer` 0..31 and `collidesWith` (bit mask) decide who touches whom. `ccd=true` for bullets.
The shape of a mesh keeps what can be felt: it is simplified to within a few millimetres, so detailed models cost no more than plain ones. A `Collider` without a `RigidBody` may be moved by code, a cutscene or its parent (doors, lifts): the solid part follows in the same frame.

```core
scene.new
add Floor position=0,-.5,0 scale=60,1,60 MeshRenderer.model=core:cube Collider={}
# door that swings and closes softly
add Door position=0,1,0 scale=1,2,.06 MeshRenderer.model=core:cube RigidBody.mass=20 Joint={type:Hinge,anchor:[-.5,0,0],axis:[0,1,0],limits:[-90,90],friction:1}
# lamp on a rope of two metres
add Hook position=3,4,0 scale=.1 MeshRenderer.model=core:cube Collider={}
add Bulb position=3,2,0 scale=.3 MeshRenderer.model=core:sphere RigidBody={} Joint={type:Distance,target:Hook,limits:[0,2]}
# water: a box, its top is the surface
add Pool position=-10,.5,0 scale=6,2,6 Water={}
add Raft position=-10,2,0 scale=2,.3,2 MeshRenderer.model=core:cube RigidBody={mass:300}
# car: a body with four wheels as children
add Car position=0,1,10 scale=1 MeshRenderer.model=core:cube RigidBody.mass=1200 Collider={shape:Box,size:[1.8,.6,4]} Vehicle={torque:500}
add FL parent=Car position=-.8,-.3,-1.3 Wheel={radius:.35,steer:35}
add FR parent=Car position=.8,-.3,-1.3 Wheel={radius:.35,steer:35}
add BL parent=Car position=-.8,-.3,1.3 Wheel={radius:.35,drive:1,handbrake:3000}
add BR parent=Car position=.8,-.3,1.3 Wheel={radius:.35,drive:1,handbrake:3000}
# somebody who walks around obstacles
add Guard position=5,0,5 MeshRenderer.model=core:human Animator={clip:"Idle@0; Walk@1.4; Run@4"} NavAgent={speed:1.4,destination:[-5,0,8],moving:true}
wait
play
set Car Vehicle.throttle=1
wait 120
get Car
get Guard
set Guard Ragdoll.active=true
wait 60
set Guard Ragdoll.active=false
nav from=0,0,3 to=8,0,-8
stop
```

- `physics()`: `raycast sphereCast overlapSphere overlapBox explode addImpulse addImpulseAt setVelocity velocity teleport waterDepth setGravity`. Rays take a layer mask and an entity to ignore, never hit sensors. `RayHit` has `entity point normal distance` and `material`: which material of the model was struck (for the sound of a step or the mark of a bullet), -1 when the collider is not the model itself.
- Characters: `CharacterController` + `physics().moveCharacter(w, e, velocity, dt)` each update; it slides, climbs steps, rides on moving platforms; read `grounded`, `velocity` (the way it really went: 0 in front of a wall, steady on stairs), `water` afterwards. Uphill it is as fast as on the level and it stays on the ground over a crest; whoever wants hills to cost strength makes the velocity smaller. Loose things below the feet carry it only as far as their mass allows. Example in `docs/code.md`.
- Vehicles: set `throttle steer brake handbrake` from code, read `speed` (m/s), `rpm`, `gear`. `type:Motorcycle` balances. Give wheels a child with the model or put the MeshRenderer on the wheel itself.
- Ragdoll: `active=true` at death or impact, false: gets up into the animation within `getUp` seconds. Works with every skinned model.
- Joints: Fixed Point Hinge Slider Distance Cone; `motor:Speed|Position motorTarget`, `spring` for soft limits, `breakForce`; read `value`, `broken`.
- `Foliage.trunk` makes scattered trees solid. Terrain, tile maps and everything with a Collider collide.

## Path finding

Nothing to bake, it follows doors, moved boxes and dug ground by itself. `NavAgent`: `target` (entity) or `a->go(point)`, `a->halt()`; event `nav.arrived`; `stuck` = no way, it goes as close as possible. With a `CharacterController` it moves through physics, without one it glides over the ground, 20 times cheaper: use that for crowds. Feed `Animator.value` from `length(a->velocity)`. `NavLink` = jump or ladder to its target, `NavArea.cost` = box to avoid, 0 = forbidden. `nav().find(a, b)`, `nav().random(around, 20, p)`, `nav().nearest(p, q)`.
