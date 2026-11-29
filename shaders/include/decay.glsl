// R18 #15 corpse / body-part decomposition (src/game/CorpseGas: game_gas_corpse.comp, game_gib_decay.comp; renderers:
// char_pose.comp, character.vert). Over game days a resting body shrinks toward its centre, its pile height sinks and,
// in the last part, it sinks below the ground; then its slot is freed (corpses: free list, gibs: ring slot free).
//   corpse decay level L (0..127, monotone): Corpse.info.z bits 3..7 (L & 31) and 14..15 (L >> 5), free bits of the
//                   corpse layout (alive 0, blood 1..2, pose 8..13, severed 16..25, rot 26..31)
//   resting gib:    Gib.vel.w = DECAY_GIB_BASE + 0.5 * d (d 0..1; 2.0 = just came to rest, not yet seen by the decay
//                   pass), Gib.pos.w = game day it came to rest + 1 (gore_update leaves resting gibs alone)
// The visual curve is fixed here (it only has to be monotone and end below the ground); the timing is balance
// (config/balance.json "rot": decayStartDays / decayDays / decayJitter, UNAPPROVED).
#ifndef TTZ_DECAY_GLSL
#define TTZ_DECAY_GLSL
#define DECAY_LEVELS 127u
#define CORPSE_FREE_MARK 0xFFFFFFFEu     // Corpse.info.z of a slot on the free list (alive bit clear)
#define C_CORPSE_FREE 11u                 // counters: depth of the corpse free-list stack (== GpuTypes.h)
#define C_CORPSE_FREE_BASE C_COUNT        // the stack itself: counters[C_COUNT + k] (CrowdSim sizes the buffer)
#define DECAY_GIB_BASE 2.25
uint corpseDecayLevel(uint z) { return ((z >> 3) & 31u) | (((z >> 14) & 3u) << 5); }
uint withCorpseDecayLevel(uint z, uint L) { return (z & ~((31u << 3) | (3u << 14))) | ((L & 31u) << 3) | (((L >> 5) & 3u) << 14); }
float corpseDecay(uint z) { return float(corpseDecayLevel(z)) / float(DECAY_LEVELS); }
float gibDecay(float velW) { return velW > 2.2 ? clamp((velW - DECAY_GIB_BASE) * 2.0, 0.0, 1.0) : 0.0; }
// uniform scale about the body's resting point (feet / joint on the ground) and the sink below it, both monotone in d
float decayScale(float d) { return 1.0 - 0.7 * d; }
float decaySink(float d) { return 0.30 * smoothstep(0.45, 1.0, d); }
#endif
