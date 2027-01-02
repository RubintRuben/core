# Animation, cutscenes, video

`asset.info model` lists clips and bones. `core:human` has: Idle Walk(1.4 m/s) Run(4) Sprint(6.5) WalkBack StrafeLeft StrafeRight Crouch CrouchWalk Jump Fall Land Wave Punch Aim Hit Die Sit.

```core
scene.new
add Floor position=0,-.5,0 scale=60,1,60 MeshRenderer.model=core:cube Collider={}
# speeds blended by value, a wave of the right arm on top, the steps call onEvent
add Hero MeshRenderer.model=core:human Animator={clip:"Idle@0; Walk@1.4; Run@4",value:2,layer:Wave,layerBone:"RightUpperArm",layerLoop:true,events:{Walk:[[.1,step],[.6,step]]}}
# holds a lamp, looks at the ball, feet stay on the ground
add Torch parent=Hero Bone={name:"RightHand",position:[0,-.1,0]} Light={intensity:600,color:[1,.6,.3]}
add Ball position=2,1.5,3 scale=.3 MeshRenderer.model=core:sphere
add Look parent=Hero position=2,1.5,3 IkTarget={bone:Head,mode:LookAt}
add FootL parent=Hero IkTarget={bone:LeftFoot,mode:Foot}
add FootR parent=Hero IkTarget={bone:RightFoot,mode:Foot}
set Camera position=0,1.5,5
# cutscene: [seconds, value, easing]; easing smooth (default) linear in out inout cut
add Shot position=4,2,4 Camera.active=false
add Intro Timeline={playing:false,cinematic:true,tracks:{camera:[[0,Shot],[4,Camera]],"Shot.position":[[0,[4,2,4]],[4,[-3,1.5,3]]],"Shot.lookAt":[[0,Hero]],bars:[[0,1]],fade:[[0,1],[1,0]],text:[[1,3,"Good morning."]],timeScale:[[2,.4],[3,1]],"Hero.Animator.clip":[[0,Idle],[1.5,Wave]],"Ball.event":[[2,kick]]}}
play
set Intro Timeline.playing=true
wait 60
shot shots/intro.png frames=0
stop
```

- Set `Animator.clip` to change the animation, it cross fades over `blendTime`. `loop=false` + `finished`. `value` picks between the parts of a blend, usually the speed. `layer` = second animation from `layerBone` downwards, `additive` for breathing or recoil.
- `rootMotion=true`: the animation moves the entity; with a CharacterController pass `rootVelocity` to `moveCharacter`.
- IK: child with `IkTarget`: `Reach` (hand to a handle), `LookAt`, `Foot` (stairs, slopes). `weight` blends.
- Tracks of a `Timeline`: `camera sound music video text fade bars timeScale shake`, for an entity `Name.position rotation scale visible lookAt at event`, and any field `Name.Component.field`. `"text": [[1, "Hello"]]` stays as long as it takes to read. Texts go through the translation. `sound: [[2, "assets/snd/door.wav"]]`. From code: `w.get<Timeline>(e)->play()`; the event `timeline.end` follows. With `cinematic` `game::inCutscene()` is true and Escape, Enter or B skips to the end, all values are then as after the last key.
- Video (mp4, wmv, mov, avi): as `baseTexture` or emissiveTexture of a material it loops silently, `video: [[0, "assets/intro.mp4"]]` in a Timeline fills the screen with sound, `video::play(path, loop)` gives the sound to a screen in the world.

## Bones moved by code

`Skeleton={bones:[...]}` puts bones of the entity's model where your code says, after clips and IK: `w.get<Skeleton>(e)->bones = {{"Spine", position, rotation}, ...}` and `w.touch(e)` each update. Places are in the space of the entity, a bone that is not named follows its parent. `game::bones(w, e)` gives name, parent and place of every bone at rest (empty until the model is loaded). For bodies whose feet stand on the real ground and whose hands hold a real weapon; for a hand on a door handle `IkTarget` is less work.
