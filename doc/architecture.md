# Engine architecture

[Project overview](../README.md) · [Development](development.md) · [Testing](testing.md) · [Modding](modding.md)

Start with the owner of the state you need to change. The world advances on
simulation ticks. A display frame samples that state; a network packet carries
only the state selected for a particular connection. Neither is a saved world.

| Owner | Responsibility | Handoff |
| --- | --- | --- |
| Universe and server world workers | Connections, world lifetime, authoritative simulation and persistence | Ordered packets, messages and owned save data |
| Headless client subworld | Local simulation and replication for that world | Packet groups and a retirement fence |
| `ClientLogic` | Client world, client Lua, UI, CPU draw preparation | One sealed command frame |
| Main thread | SDL events, windows, platform SDKs, native graphics and presentation | Input with the displayed camera, presentation acknowledgment |
| Lighting worker | Visual light propagation | Completed map and its origin |
| Audio callback | Playback cursors, mixing and output | Samples for the audio device |

## Worlds and entities

### Identity and registration

An entity ID names an entity in one world at one time. Removal, travel or a
later registration can reuse it. Keep the complete registration handle for
work queued against a live instance. Check it again at consumption: a delayed
replica death must not remove the replacement with the same numeric ID.

[EntityMap](../source/game/StarEntityMap.cpp) provides world and spatial lookup.
The [registry](../source/game/StarEntityRegistry.cppm) associates components
with live registrations. It checks the full handle, including generation,
not just the sparse slot. Membership changes immediately; storage reclamation
can wait for the outermost borrow. Dense rows can move on removal. Never keep a
row reference across structural changes or use dense iteration as game order.

Spatial queries preserve world wrapping, deduplication and traversal order.
A callback can change the map. Keep candidate membership stable for the pass
and distinguish a candidate from an entity that is still live. First-hit
queries stop at the first accepted candidate or error.

Every entity type uses the same registration and spatial index. A registration
selects capabilities, not a second owner. The type tag alone does not prove a
native implementation, especially for scripted hosts.

| Registrations | Ordered work |
|---|---|
| Player, NPC, monster | Actor movement and status bindings; player input or AI on the owner, interpolation on replicas |
| Projectile, item drop | Script-free masters can advance directly and queue removal by handle. Scripted instances and replicas keep their callbacks. |
| Plant, object | Tile membership and native tile operations where available; preserve script callbacks. |
| Vehicle, plant drop, stagehand | Normal entity callback; participate in spatial, motion, damage and other views by capability. |

A type-ordered pass borrows membership, not a copy of each native binding.
The slot stays addressable across a nested update, but retirement immediately
invalidates its spatial node. Stop at retirement even inside position or bounds
sampling. A replacement joins a new pass, never the remainder of the old one.

### Simulation and scheduling

The owner controls publication and observable callback order. Parallel work
uses prepared inputs, not arbitrary access to the owner's Lua state or live
world. Both direct and [stdexec](building.md#optional-nvidiastdexec-execution-backend)
batches join before publication. Ordered reductions use fixed partitions.
Irregular geometry can instead claim shrinking ranges, with results keyed by
input index: a scratch slot can serve several nonadjacent ranges. The earliest
failing input range wins, not the first worker to finish. Cancellation can
skip unstarted work; running work must retire before its inputs are released.

Motion, perception, stat and combat jobs distinguish read-only inputs from
private results. A worker cannot write back to its inputs. Conflicting access
or a callback ends the parallel wave. Join and commit locally where the result
is needed, not at a new world-wide barrier between actors.

NPCs and monsters take one ordered turn per live registration on both server
and client. Masters run due decisions, consume current or replayed movement
intent, then advance status, equipment and animation before the next actor.
Only a quiet script can sleep: a message or completion can reschedule a decision
in the same turn. A knocked-out monster stops deciding but still moves, advances
effects and animates until its countdown expires. Removal during a callback
ends that registration's turn; ID reuse cannot transfer work to a replacement.

Replicas interpolate instead of deciding. They animate between packets without
deriving a new authoritative pose. NPC equipment samples the moved body; monster
emitters sample the previous position before replica movement. A save restores
script storage, not pending movement commands or a scheduler phase.

Each locally owned player runs its own turn, even when another character has
focus. Input is latched before deployment scripts. Interaction presses have a
later cutoff, just after deployment. Movement preserves the wrapped aim offset;
tech and generic scripts then see the new position. Their movement requests
wait for the next tick, while tools still receive the latched moves. Status
and equipment updates precede tool use; `postUpdate` follows damage and effects.

Remote players interpolate movement, tech and status without replaying local
input. A scripted movement pose can change the displayed body and legacy
network state, not collisions, landing events or footsteps. Teleport, death,
seating and tech overrides take priority even if started after the turn.

Player, NPC and monster controls use the same motion rules. A turn applies
acceleration, force and velocity targets in order, with speed limits between
commands. Locomotion uses the last sampled immersion; buoyancy and friction
use the new footprint after contact resolution. Path steps replace integration
but still sample liquids and force regions. The spatial index publishes the
final pose, including a moving seat, before the next entity's turn.

The same actor registration borrows the status controller's resource rows.
Named Lua writes, regeneration, damage and replication read one balance, not
copies synchronized at the end of a tick. Independent rows can advance together
within a turn, never ahead of another actor's scripts. A modifier edit replays
only affected stats in group order, then updates dependent caps and rates.
Static effects without work can sleep; timers still subtract each step and
expiry callbacks see the live results of earlier callbacks. Area sources use
the spatial index, with current geometry sampled at the normal environment poll.

Combat registers emission and reception independently. A source can reuse its
wrapped attack geometry, not a victim's team, immunity or pose. It selects hits
in spatial order before applying any of them. Each admitted hit consumes its
cooldown, samples radial knockback and runs the attacker's hit hook before the
target's damage script. The script owns health changes; actor hooks observe
the resulting damage history. A death hook can retire another entity, but it
cannot repeat its own drops or retire a replacement that reused the same ID.

World admission is shared within one execution runtime. Under contention,
three foreground admissions give way to a waiting background world. Joined
helpers occupy lanes too. Waiting worlds take priority over new helper claims;
an owner that cannot borrow a lane continues inline. Parked worlds keep fixed
simulation steps and can wake for clients or messages.
Admission wait, elapsed owner time and CPU time are different measurements.

`/worldserver.config:navigationNodesPerTick` defaults to `0` for immediate
processing. A positive value budgets primary movement-controller search slices,
not elapsed time, physics substeps, bridge checks or synchronous Lua searches.
Pending searches resume on later ticks. Work outside player windows can wait
three additional rounds without changing physics or script cadence.

### Persistence and shutdown

A save captures the inputs needed by its encoders. All encoders retire before
the writer starts; a failed or cancelled encode skips the write. Enqueuing a
request is not a commit. A foreground sector load, export, explicit sync or
shutdown can wait for an outstanding write. Export alone does not publish a new
database root. Drain pending reads and writes before releasing their world.

Stopping a server worker interrupts its tick wait without running another
step. Clients and storage remain available for migration, final packets and
chunk export. Messages still in the stopped worker's inbox fail rather than
running after a restart.

Player, ship and backup files follow the character save's physical basename.
Damaged saves remain on disk. Never use live storage for [replay or tests](testing.md#simulation-traces-and-offline-replay).

## Network and frame preparation

See [compatibility identity](modding.md#asterbound-compatibility-identity) for
protocol versions and the distinction between product, asset and wire identity.

### Joining and monitoring a world

The server prepares the world-start and central-structure packets before
registering the connection. If preparation fails, the ID remains free and
neither packet is sent. The world script's `addClient` hook sees a registered
client; effects already performed by a script are not rolled back.

`worldClientStateUpdateDelta` is a positive interval in simulation ticks.
Changing the main player sends state immediately. A periodic empty delta is
still meaningful: the server resolves player and presence entities again so
movement can expose new sectors without a camera or ID change. Incomplete
updates retain the previous window, player and presence list together. Switching
worlds clears entity IDs but keeps the camera window and negotiated protocol.

### Operation origins

Replication authority and responsibility for an operation are separate. A
server-owned projectile can act for a player. A client operation identifies
the admission to this world and, when known, the particular player registration.
Changing focus does not transfer outstanding work. Disconnecting or reusing
an ID does not turn old work into server work or grant it to a new player.

Nested scripts, delayed actions and projectile descendants retain the initiating
origin. A gameplay source ID alone is not proof of a remote sender. These
origins are local to the running world, not part of saves or replication.

### Replication and clocks

- `entityUpdateDelta`, `stepLead` and `stepMaxDistance` use legacy 60 Hz steps,
  independent of simulation and display rates. Disabling interpolation stops
  tracking and extrapolation, not transmission. Initial synchronization needs
  a heartbeat followed by a logic update. Later heartbeats affect subsequent
  packets immediately; smoothing and distance limits run on the next update.
- Remote world entry and individual oversized entity creations share a
  transfer budget, separate from the 16 MiB ordinary backlog. Each connection
  can have one such transfer in flight; the server allows eight with a combined
  send window of 512 MiB. An entity creation must fit a 64 MiB frame. Other
  packets in the batch still count toward the ordinary backlog. Progress
  renews the 120-second idle timeout. Exceeding a limit disconnects the affected peer.
- Asterbound peers that negotiate `asterboundWorldStartFragmentsV2` stream
  large entries in 512 KiB pieces. The client decodes the ordered stream as
  it arrives and initializes the world only after the final piece. Both ends
  still need enough memory for the world data itself. Peers without this
  capability (including V1-only peers) receive an ordinary
  world start followed by property updates. Small properties take priority;
  scripts on these clients may initially see incomplete properties. The
  world template and each indivisible legacy property must still fit their
  respective 64 MiB frames. Local single-player entry does not use fragments.
- Peers that also negotiate `asterboundWorldPropertyDeltaV1` retain the last
  entry properties for the three most recently visited main worlds on this
  connection. Revisiting one sends changed keys and explicit removals, not the
  entire property map. Live updates do not change the entry baseline. Cache
  misses and reconnects use full properties; templates still travel in full.
- Decoders borrow packet bytes synchronously. Decoded fields own their data.
  Missing deltas still deliver an empty update to each entity owned by that
  connection. Do not suppress empty forwarding packets as redundant.
- Subworld packet groups inherit the enclosing stream's compatibility version.
  Replace the ID and children together only after reading a complete group,
  including an empty one. A deleted chunk differs from a present empty chunk.
- A [Lua entity snapshot](lua/openstarbound/world.md) reflects the local
  instance. A replica can contain initialized defaults for unsynchronized
  inventory, quests or script storage. Check authority and completeness before
  treating it as a save.

When a ship or custom world loses its owner, a stopped worker can still have
guests. Export the live world without unloading their sectors. Only persistent
masters enter the save. Guests keep their replicas and final packet queues until
departure; the world closes after the last registration leaves. A failed world
does not replace the owner's last good snapshot.

### Headless client subworlds

A subworld samples timing once per step. Pause or zero time scale stops
simulation, not packet and message handling. Headless worlds do not need the
main world's display history. On natural retirement, send completed packet
groups before requesting detach. Peer stop or disconnect must not flush stale
groups. ID reuse waits for the negotiated retirement fence.

A faulted worker discards groups not yet handed to the connection. After join,
the owner reports the original error with its subworld ID. A safely closed
subworld need not disconnect the main client; teardown failures still propagate.

## Independent simulation and rendering

### Thread ownership

Main polls SDL and owns windows, Vulkan and native callbacks. `ClientLogic`
updates the client world, runs client Lua and prepares draws. While main consumes
an owned frame, the worker can run more fixed ticks. The next draw preparation
waits for presentation acknowledgment so ImGui is never mutated concurrently.
Window, clipboard, SDK and ordered renderer requests are synchronous barriers.
This design does not make live worlds or Lua contexts concurrently accessible.

### Display rate and scheduling

`renderFpsLimit` defaults to `0` (uncapped); positive fractional limits are
supported. VSync or the driver can impose a lower rate. Graphics stages both
settings until **Apply**. Changing the cap keeps motion history; changing the
simulation rate resets interpolation endpoints without adding a display slot.

For older mods that draw at simulation positions, set `worldInterpolation`
to `false` in `starbound.config` to show the latest tick for both the world
and camera. This does not cap the display rate, change simulation speed or
override a script's own animation clock. The default is `true`.

Gameplay Lua drawing shares the world's camera, entity sample and display
fraction. Use `camera.renderInterpolation()` between cached poses,
`camera.renderTime()` for animations that follow simulation time, and
`camera.renderDelta()` for real seconds between frames, including while
paused. These values are sampled once per frame, not per pane or clock read.
Lua's `os.clock()` remains a CPU timer.

A scheduler pass runs at most `maxFrameSkip + 1` due simulation ticks. A backward
clock change or more than 250 ms of debt resynchronizes deadlines with one
immediately due tick. While a frame is in flight, logic deadlines and completion
notifications can independently wake the worker. Minimizing a Vulkan window
suspends draw preparation, not simulation.

### Presentation and tick-owned effects

Presentation samples the previous and current tick states after main-thread
frame setup, normally adding one tick of visual latency without extrapolating
gameplay. Camera, entity poses, particles and overlays share a display sample.
Pausing selects current state. World or player replacement, reload, teleport and
large corrections reset history. For small scripted teleports use
[`mcontroller.resetPresentation()`](lua/movementcontroller.md), not on every move.

Input uses the camera, wrap geometry, viewport and zoom displayed when the
event was collected. A skipped presentation cannot change that transform.
A resize can change the next tick's streaming window before a new camera has
been displayed. Terrain and liquids share one tile-to-screen transform.

Timers, beam transitions, gameplay lighting, audio and one-shot effects belong
to ticks, even offscreen. Collect live events before entity destruction; collect
only new death effects afterward. Display sampling never writes interpolated
positions back to movement controllers. Cosmetic noise must not consume the
gameplay random stream.

A Lua pane's `render()` can run several times between updates, or not at all.
Advance gameplay, timers and queues in `update(dt)`. Rebuild ImGui widgets in
`render()`; the engine owns frame begin/end. See the [pane lifecycle](lua/openstarbound/scriptpane.md#shared-script-pane-runtime)
and [camera API](lua/openstarbound/camera.md).

### Command transport and GPU resources

One sealed CPU frame owns its vertices and upload pixels, retaining immutable
asset images, taking ownership of glyph bitmaps and copying borrowed pixels.
It refers to renderer resources by numeric ID. Main consumes detached views
synchronously. Texture pins protect
atlas coordinates until pending batches flush. Preserve the order of overlapping
transparent layers, scissor and effect changes, repeated post-processing, UI and
cinematics. A graph of possible passes is not a record of executed draws.

Vulkan's two GPU slots are independent of the CPU frame. A timeline or per-slot
fences track completion; acquire and present use binary semaphores. Only completed
slots may release old resources, reset descriptor pools or reclaim upload slices.
A burst can use temporary upload buffers instead of waiting mid-frame.

Game coordinates and framebuffer sampling use a bottom-left origin. Flip once
when copying to the presentation image; ImGui then uses window coordinates.
A zero-sized or out-of-date presentation retires commands without acknowledging
a displayed camera. Passing `oldSwapchain` retires it even if creation fails;
recovery must create a fresh chain rather than acquire from a retired one.

For linear output, decode sprite colors before filtering and vertex colors
before interpolation. Apply exposure and highlight compression once at the
scene/UI boundary. SDR encodes to sRGB before UI; HDR10 composes UI in linear
paper-white space before BT.2020 conversion and PQ encoding. See [output settings](building.md#output-color-and-hdr10)
and [shader contracts](enhanced-lighting-shader.md).

### Lighting

The world owner collects terrain, sky, entity and particle inputs. An asynchronous
worker propagates an owned grid without traversing live sectors. Newer requests
can replace pending work. Display takes the latest completed map **with its
origin**, not necessarily the result requested this frame. Reset prevents old
work publishing into a new world; synchronous mode fences async publication.

The renderer owns its copy before the displayed storage is recycled. Shader
optics and surface passes do not change CPU propagation or gameplay queries such
as `world.lightLevel`. See [surface effects](enhanced-lighting-shader.md).

## Assets and Lua lifetime

A virtual asset path selects a definition and its ordered patches. The definition,
a patch, a script and the caller can come from different providers. A vanished
loose patch is skipped only when its absence is confirmed; unreadable files,
broken links and invalid content remain errors. Clearing cached data does not
retry a retained failure; a hot reload permits repaired content to load.

`require` runs in the caller's environment and coroutine, once per context on
success. Only bytecode is shared. A cycle reports the asset chain. A failed
module can be retried without rolling back successful dependencies or side
effects. Reload invalidates bytecode; existing contexts need recreation to run
loaded modules again. Do not mix revisions during a load.

`LuaBaseComponent` owns execution, reload and shutdown. Retirement waits for the
outermost call. Keep host services and entity context through deferred teardown;
join workers before removing bindings. Evaluation errors leave the context
usable. See [failure isolation](modding.md#script-failure-isolation) and
[entity diagnostics](modding.md#identifying-a-failing-entity).

## Audio and shutdown

Instance volume is a linear gain applied once alongside group, global and
positional gains. Pitch ramps span callback buffers. Global speed zero pauses
Effects and Instruments cursors, not Music, Cinematic, ramps or wall-clock
scheduling. Keep mixer voice order and per-voice clipping stable. Selecting a
score schedules compilation on the next client tick; stopping also cancels a
pending selection and silences already submitted voices.

Stop audio callbacks and client services first. Release SDK and Vulkan resources
while the Root logger is alive, destroy the application on its worker, then join
and tear down ImGui and SDL on main. See [threading and cancellation](development.md#threading-and-cancellation).

## Upstream references

Selected OpenStarbound sources for compatibility-sensitive behavior:

- Image directives: [color caching](https://github.com/OpenStarbound/OpenStarbound/commit/0cfbeb5f), [regional processing and cropping](https://github.com/OpenStarbound/OpenStarbound/commit/c4e5b17a), [replacements](https://github.com/OpenStarbound/OpenStarbound/commit/e1d575cd), [scaling](https://github.com/OpenStarbound/OpenStarbound/commit/334ad9fb), [scheduling](https://github.com/OpenStarbound/OpenStarbound/commit/549af71b), [empty images](https://github.com/OpenStarbound/OpenStarbound/commit/f097a32d) and [dirty regions](https://github.com/OpenStarbound/OpenStarbound/commit/6fe1c895). Preserve transparent RGB, sampling and legacy rounding for generated `?replace` keys and [sbgen](https://github.com/OpenStarbound/sbgen) selectors.
- Resources: [texture cleanup](https://github.com/OpenStarbound/OpenStarbound/commit/21e584d2), [referenced images](https://github.com/OpenStarbound/OpenStarbound/commit/3f33581f) and [loose patches](https://github.com/OpenStarbound/OpenStarbound/commit/8852bada).
- Gameplay and UI: [blueprints](https://github.com/OpenStarbound/OpenStarbound/commit/9814f594), [damage kinds](https://github.com/OpenStarbound/OpenStarbound/commit/b37ef403), [sleeves](https://github.com/OpenStarbound/OpenStarbound/commit/75eb1c9d), [force bounds](https://github.com/OpenStarbound/OpenStarbound/commit/b66ad015), [chat bubbles](https://github.com/OpenStarbound/OpenStarbound/commit/9f412531) and [text overflow](https://github.com/OpenStarbound/OpenStarbound/commit/be262918).
