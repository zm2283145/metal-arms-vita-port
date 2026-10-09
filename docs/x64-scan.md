# x64 scan inventory

Unique diagnostics: 2066 warnings, 1 errors.

| Code | Meaning | Count |
|---|---|---|
| C4312 | integer of smaller size converted to pointer | 626 |
| C4267 | size_t narrowed to 32-bit integer | 548 |
| C4311 | pointer truncated to a smaller integer | 447 |
| C4302 | truncation (pointer/handle to smaller type) | 445 |

## By area (pointer-size warnings, excluding C4267)

| Area | Count |
|---|---|
| `ma/Lib/Fang2` | 963 |
| `ma/App/ma` | 519 |
| `ma/Lib/SmallAMX` | 21 |
| `port` | 15 |

## Top files (pointer-size warnings, excluding C4267)

| File | Count |
|---|---|
| `ma/App/ma/MAScriptTypes.cpp` | 294 |
| `ma/Lib/Fang2/fvis.cpp` | 132 |
| `ma/Lib/Fang2/dx/fdx8audio.cpp` | 89 |
| `ma/Lib/Fang2/dx/fdx8load.cpp` | 81 |
| `ma/Lib/Fang2/fgamedata.cpp` | 69 |
| `ma/Lib/Fang2/FScriptTypes.cpp` | 68 |
| `ma/Lib/Fang2/flinklist.cpp` | 57 |
| `ma/Lib/Fang2/dx/fdx8sh.cpp` | 52 |
| `ma/Lib/Fang2/fheap.cpp` | 35 |
| `ma/Lib/Fang2/fsndfx.cpp` | 30 |
| `ma/App/ma/Actor.cpp` | 30 |
| `ma/Lib/Fang2/ftext.cpp` | 28 |
| `ma/Lib/Fang2/fshaders.cpp` | 27 |
| `ma/Lib/Fang2/fanim.cpp` | 26 |
| `ma/Lib/Fang2/fang.cpp` | 25 |
| `ma/App/ma/Ai/AIKnowledge.h` | 24 |
| `ma/Lib/SmallAMX/amx.c` | 21 |
| `ma/Lib/Fang2/fcamanim.cpp` | 21 |
| `ma/Lib/Fang2/flinklist.inl` | 18 |
| `ma/Lib/Fang2/dx/fDX8AMem.cpp` | 16 |
| `ma/Lib/Fang2/Fworld.cpp` | 16 |
| `ma/Lib/Fang2/faudio.cpp` | 14 |
| `ma/App/ma/Ai/AIThoughtsGeneric.cpp` | 14 |
| `ma/Lib/Fang2/frenderer.cpp` | 13 |
| `ma/Lib/Fang2/fres.cpp` | 12 |
| `ma/App/ma/Ai/AIBrainUtils.cpp` | 12 |
| `ma/App/ma/BotTalkInst.cpp` | 12 |
| `ma/Lib/Fang2/fresload.cpp` | 11 |
| `ma/App/ma/BotTalkData.cpp` | 11 |
| `ma/Lib/Fang2/fsound.cpp` | 10 |
| `ma/Lib/Fang2/dx/fdx8tex.cpp` | 9 |
| `ma/Lib/Fang2/FScriptSystem.cpp` | 9 |
| `ma/Lib/Fang2/dx/fdx8mesh_coll.cpp` | 8 |
| `ma/Lib/Fang2/FScriptInst.cpp` | 8 |
| `ma/App/ma/bot.cpp` | 8 |
| `ma/Lib/Fang2/dx/fdx8file.cpp` | 6 |
| `ma/Lib/Fang2/fhash.cpp` | 6 |
| `ma/Lib/Fang2/Fmesh.cpp` | 6 |
| `port/gcdata.cpp` | 6 |
| `ma/App/ma/Ai/ftl.h` | 6 |

## Errors (compilation blockers on x64)

- `ma/App/ma/Ai/AIGraph.cpp:1283` C2338: static assertion failed: 'GameCube graph header layout changed'
