# Sly 3 campaign progress

Windows x64 verification for the European v1.00 (`SCES-53409`) and USA (`SCUS-97464`) retail discs. Both install from the player’s ISO and boot from extracted data. Continuous runs from New Game through the credits are pending on both editions.

The first per-map baseline was recorded on **2026-12-03** at `ff8c3bf`. The unmodified `v0.3.157` release is the build reference. It built on Windows x64 and its extractor accepted the tested USA disc. Comparable map-by-map results start with the ledger below. [Detailed runtime evidence](Sly3-Release/STATUS.md#pal-and-usa-campaign-verification)

## Verified progress by episode

Each percentage is the rounded average of the map scores for that episode. PAL and USA are measured independently. The total averages the individual map entries, with separate entries for the Prelude and finale uses of `m_ext`. Menu records sit outside the totals.

```mermaid
---
config:
  xyChart:
    width: 820
    height: 565
    xAxis:
      labelFontSize: 13
  themeVariables:
    xyChart:
      plotColorPalette: '#416dce'
---
xychart-beta horizontal
    x-axis ["Prelude · PAL 80%", "Prelude · USA 80%", "Hazard Room · PAL 60%", "Hazard Room · USA 60%", "Venice · PAL 64%", "Venice · USA 56%", "Outback · PAL 31%", "Outback · USA 29%", "Holland · PAL 28%", "Holland · USA 28%", "China · PAL 33%", "China · USA 30%", "Pirates · PAL 25%", "Pirates · USA 25%", "Kaine finale · PAL 28%", "Kaine finale · USA 28%"]
    y-axis "Verification score (%)" 0 --> 100
    bar [80, 80, 60, 60, 64, 56, 31, 29, 28, 28, 33, 30, 25, 25, 28, 28]
```

## How to read the score

Each cell is **baseline → current**. The baseline stays fixed. The score is the highest consecutive verification step supported by evidence for that edition.

| Score | Evidence required |
| ---: | --- |
| 0% | No qualifying run has been recorded in this ledger. |
| 20% | The native Windows build loads the authored map from extracted retail data. |
| 40% | Normal input completes an authored objective or advances an authored sequence. |
| 60% | Required objectives within the map pass and the original exit or next story transition works. |
| 80% | A cold restart resumes from the first available legitimate save and preserves the completed progress. |
| 100% | The map passes on the ordinary campaign route, with the applicable graphics, audio and input checks at normal speed. |

An isolated checkpoint can prove loading or a specific objective. A map completion needs the preceding authored sequence verified as well. A dash in the evidence column indicates that the ledger has no result for that map. The scores track test coverage, and the time remaining depends on the defects each test reveals.

## Level-by-level verification

The PAL and USA retail world tables contain the same 40 IDs. `m_ext` is shared by the Prelude and the Kaine finale, so the two story passages are scored independently. The entry for `sampler_menu` records its place in the table.

### Prelude

| World ID | Native map | PAL v1.00 | USA | Latest evidence |
| ---: | --- | ---: | ---: | --- |
| 35 | `m_ext` | 80% → 80% | 80% → 80% | Original exit and cold resume of the completed Prelude on both discs. |

### Hazard Room

| World ID | Native map | PAL v1.00 | USA | Latest evidence |
| ---: | --- | ---: | ---: | --- |
| 2 | `i_trainer` | 60% → 60% | 60% → 60% | Both authored lessons complete and the menu returns to episode selection. |

### Venice

| World ID | Native map | PAL v1.00 | USA | Latest evidence |
| ---: | --- | ---: | ---: | --- |
| 3 | `v_ext` | 40% → 40% | 40% → 40% | Recon, Canal Chase and Octavio’s four photos and eavesdrop finished and cold resumed on both discs. The hub still has later jobs. |
| 4 | `v_canal` | 80% → 80% | 80% → 80% | Both editions sank all three boats with their original health, returned to Venice and cold resumed the resulting autosave. |
| 5 | `v_apt` | 40% → 40% | 40% → 40% | PAL reached the final password check. Both editions collected the third safe and replayed the same guard’s second prompt in checkpoint tests. |
| 6 | `v_gauntlet` | 80% → 80% | 40% → 40% | PAL finished Into the Depths and cold resumed. Both editions crossed the synchronized doors and reached the third timed door. |
| 7 | `v_interpol` | 80% → 80% | 80% → 80% | Both original Interpol escapes continued into the chase and produced a Recon autosave that was reopened. |

### Outback

| World ID | Native map | PAL v1.00 | USA | Latest evidence |
| ---: | --- | ---: | ---: | --- |
| 8 | `o_ext` | 40% → 40% | 40% → 40% | Search for the Guru and the first day’s later objectives have PAL progress. The USA stockade was checked separately. |
| 9 | `o_quarry` | 0% → 40% | 0% → 40% | Both editions entered normally, cleared three guards and caught the first red scorpion in Big Truck training. The USA replay used a copy of the PAL post-cave save. |
| 10 | `o_arena` | 0% → 20% | 0% → 20% | Both editions loaded in the native startup check. |
| 11 | `o_cave_a` | 0% → 20% | 0% → 20% | Both editions loaded in the native startup check. |
| 12 | `o_cave_b` | 20% → 20% | 0% → 20% | PAL loaded in the native world survey. USA also passed the native startup check. |
| 13 | `o_bar` | 0% → 20% | 0% → 20% | Both editions loaded in the native startup check. |
| 14 | `o_cave_murray` | 60% → 60% | 40% → 40% | PAL defeated all three drills and exited the cave. Both editions broke the first obstacles and opened the piston door. |

### Holland

| World ID | Native map | PAL v1.00 | USA | Latest evidence |
| ---: | --- | ---: | ---: | --- |
| 15 | `h_ext` | 40% → 40% | 40% → 40% | The opening led to the hotel on both discs. Castle checkpoint replays reached the Baron’s window on both discs. PAL continued to the outer tower pipe. |
| 16 | `h_hotel` | 60% → 60% | 60% → 60% | Dimitri’s conversation and the hotel exit activated the next castle task on both discs. |
| 17 | `h_hangar_a` | 0% → 20% | 0% → 20% | Both editions loaded in the native startup check. |
| 18 | `h_hangar_b` | 0% → 20% | 0% → 20% | Both editions loaded in the native startup check. |
| 19 | `h_hangar_c` | 0% → 20% | 0% → 20% | Both editions loaded in the native startup check. |
| 20 | `h_sewer` | 0% → 20% | 0% → 20% | Both editions loaded in the native startup check. |
| 21 | `h_dogfight` | 0% → 20% | 0% → 20% | Both editions loaded in the native startup check. |
| 22 | `h_hack` | 0% → 20% | 0% → 20% | Both editions loaded in the native startup check. |

### China

| World ID | Native map | PAL v1.00 | USA | Latest evidence |
| ---: | --- | ---: | ---: | --- |
| 23 | `c_ext` | 40% → 40% | 40% → 40% | Both editions finished the Van job and cold resumed in China. Ordinary pickpocketing then added coins that persisted after another restart. |
| 24 | `c_intro` | 60% → 60% | 40% → 40% | The fireworks and lift sequence led to the flashback on both discs. PAL also cleared the earlier bamboo objectives. |
| 25 | `c_flashback` | 60% → 60% | 60% → 60% | The flashback finished and returned to the China hub on both discs. |
| 26 | `c_forest` | 0% → 20% | 0% → 20% | Both editions loaded in the native startup check. |
| 27 | `c_apt` | 20% → 20% | 0% → 20% | PAL loaded in the native world survey. USA also passed the native startup check. |
| 28 | `c_hall_a` | 20% → 20% | 0% → 20% | PAL loaded in the native world survey. USA also passed the native startup check. |
| 29 | `c_hall_b` | 0% → 20% | 0% → 20% | Both editions loaded in the native startup check. |
| 30 | `c_tilt_hall` | 0% → 20% | 0% → 20% | Both editions loaded in the native startup check. |

### Pirates

| World ID | Native map | PAL v1.00 | USA | Latest evidence |
| ---: | --- | ---: | ---: | --- |
| 31 | `p_ext` | 20% → 20% | 0% → 20% | PAL loaded through the episode chooser. USA also passed the native startup check. |
| 32 | `p_at_sea` | 40% → 40% | 40% → 40% | Both editions completed the second battle, accepted the tally and sailed into the third battle. |
| 33 | `p_dive` | 0% → 20% | 0% → 20% | Both editions loaded in the native startup check. |
| 34 | `p_island_map` | 0% → 20% | 0% → 20% | Both editions loaded in the native startup check. |

### Kaine finale

| World ID | Native map | PAL v1.00 | USA | Latest evidence |
| ---: | --- | ---: | ---: | --- |
| 35 | `m_ext` | 40% → 40% | 40% → 40% | Ordinary PAL and USA routes defeated the land beast, freed Sly and reached the Guru’s shark objective. |
| 36 | `m_underwater` | 0% → 20% | 0% → 20% | Both editions loaded in the native startup check. |
| 37 | `m_vault` | 0% → 20% | 0% → 20% | Both editions loaded in the native startup check. |
| 38 | `m_gauntlet` | 0% → 20% | 0% → 20% | Both editions loaded in the native startup check. |
| 39 | `m_boss` | 20% → 40% | 0% → 40% | Boss checkpoint replays completed Carmelita’s phase and triggered the ending transition. Both regions’ ending movies decoded in full. An earlier PAL boss replay also grabbed the flying machine and reached the cover sequence. |

### Retail menu records

| World ID | Native map | PAL v1.00 | USA | Latest evidence |
| ---: | --- | ---: | ---: | --- |
| 0 | `dvd_menu` | 40% → 40% | 40% → 40% | Episode selection worked after a cold resume on both discs. |
| 1 | `sampler_menu` | — | — | The retail world table has a placeholder with no world file. |

## Progress history

| Date | Reference commit | PAL | USA | Evidence |
| --- | --- | ---: | ---: | --- |
| 2026-12-03 | `ff8c3bf` | 26% | 21% | First scored snapshot from native Windows campaign and checkpoint results. |
| 2026-12-03 | `feb0ba2` | 35% | 33% | An additional 18 PAL and 23 USA startup checks passed. Every playable retail map now has a recorded native load on both discs. |

| 2026-12-03 | `708a745` | 36% | 34% | Native quarry replays started Big Truck training, and separate boss checkpoint replays completed the final job on both discs. |

Update a map’s current score and evidence when a dated test proves another step or finds a regression. Record the test’s commit, edition and save or checkpoint in the runtime status. When a score changes, update both graphs and add a history row. Keep the two baseline scores for each map fixed.
