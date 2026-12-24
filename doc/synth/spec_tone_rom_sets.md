# ROM の FM 音色一覧

<!-- tools/gen_tone_table/generate_tone_table.py が生成する。手で直さない -->

ROM の音色セットが持つ音色を、バンク（MSB:LSB）と Program ごとに並べる。音色名は WOPN に入っている名前で、名前のない音色は（名前なし）とする。GM の列は内蔵の GM 音色で、名前は GM の音色名である。Note On でどの音色を使うか（定義のないアドレスの代わり）は、[design_tone_bank.md](design_tone_bank.md#2-アドレスと検索順序) で決まる。

## 1. バンク

| 音色セット | MSB:LSB | 音色数 | 入力 |
|---|---|--:|---|
| GM | 0:0 | 128 | `fmmidi.wopn` |
| XG | 0:0 | 128 | `xg.wopn` |
| XG | 0:1 | 10 | `xg.wopn` |
| XG | 0:3 | 4 | `xg.wopn` |
| XG | 0:6 | 5 | `xg.wopn` |
| XG | 0:8 | 8 | `xg.wopn` |
| XG | 0:12 | 6 | `xg.wopn` |
| XG | 0:14 | 3 | `xg.wopn` |
| XG | 0:16 | 7 | `xg.wopn` |
| XG | 0:17 | 2 | `xg.wopn` |
| XG | 64:0 | 44 | `xg.wopn` |

## 2. Program ごとの音色

MSB 0 のバンクの音色を、Program ごとに 1 行に並べる。バリエーション（MSB 0、LSB 1 以上）の列には、定義のあるものだけを `MSB:LSB 音色名` で書く。要点だけ書くと、GM の音色セットでは、どのバンクを選んでも GM の列の音色で鳴る。XG の音色セットでは、定義のないバリエーションは同じ Program の XG 0:0 の音色で鳴る。

| Program | No. | GM | XG 0:0 | XG バリエーション |
|--:|--:|---|---|---|
| 0 | 1 | Acoustic Grand Piano | GrandPiano | 0:1 GrandPiano |
| 1 | 2 | Bright Acoustic Piano | BrightPiano | 0:1 BrightPiano |
| 2 | 3 | Electric Grand Piano | ElectricPiano (Animatics) | 0:1 ElectricPiano (Animatics) |
| 3 | 4 | Honky-tonk Piano | HonkyTonk (SonicModded) | 0:1 HonkyTonk (SonicModded) |
| 4 | 5 | Electric Piano 1 | RhodesPiano | 0:1 RhodesPiano |
| 5 | 6 | Electric Piano 2 | ChorusPiano(TiniToon) | 0:1 ChorusPiano(TiniToon)<br>0:12 （名前なし） |
| 6 | 7 | Harpsichord | Harpsichord (Adams) | 0:1 Harpsichord (Adams) |
| 7 | 8 | Clavi | Clavinet | 0:1 Clavinet |
| 8 | 9 | Celesta | Celesta |  |
| 9 | 10 | Glockenspiel | Glockenspiel |  |
| 10 | 11 | Music Box | MusicBox |  |
| 11 | 12 | Vibraphone | Vibraphone (Nineko) | 0:1 Vibraphone (Nineko) |
| 12 | 13 | Marimba | Marimba (Aladdin) | 0:1 Marimba (Aladdin) |
| 13 | 14 | Xylophone | Xylaphone (Aladdin) |  |
| 14 | 15 | Tubular Bells | TubularBells (Animatics) |  |
| 15 | 16 | Dulcimer | Dulcimer |  |
| 16 | 17 | Drawbar Organ | Hammond (Nineko) |  |
| 17 | 18 | Percussive Organ | PercusiveOrgain (Action52) |  |
| 18 | 19 | Rock Organ | RockOrgan |  |
| 19 | 20 | Church Organ | ChurchOrgan |  |
| 20 | 21 | Reed Organ | ReedOrgan |  |
| 21 | 22 | Accordion | Accordeon |  |
| 22 | 23 | Harmonica | Harmonica (Sonic) |  |
| 23 | 24 | Tango Accordion | Tango Accordion |  |
| 24 | 25 | Acoustic Guitar (nylon) | NylonGuitar(HellRoll) | 0:16 NylonGuit2 |
| 25 | 26 | Acoustic Guitar (steel) | SteelGuitar(HellRoll) | 0:16 Steel guitar |
| 26 | 27 | Electric Guitar (jazz) | JazzGuitar |  |
| 27 | 28 | Electric Guitar (clean) | CleanGuitar (Columns III) |  |
| 28 | 29 | Electric Guitar (muted) | MutedGuitar (Aladdin) |  |
| 29 | 30 | Overdriven Guitar | Overdrive (OPL3) |  |
| 30 | 31 | Distortion Guitar | Distortion (OPL3) | 0:12 Distortion (OPL3) |
| 31 | 32 | Guitar Harmonics | Guitar Harmonics(Hellfire) |  |
| 32 | 33 | Acoustic Bass | AcousticBass (Sonic) |  |
| 33 | 34 | Electric Bass (finger) | FingerBass (Sonic) |  |
| 34 | 35 | Electric Bass (pick) | PickBass | 0:6 Pick Bass 2 |
| 35 | 36 | Fretless Bass | FretlessBass(Aladdin) |  |
| 36 | 37 | Slap Bass 1 | SlapBass1 |  |
| 37 | 38 | Slap Bass 2 | SlapBass2 |  |
| 38 | 39 | Synth Bass 1 | SynBass1 (DynaBros.) |  |
| 39 | 40 | Synth Bass 2 | SynBass2 (Nineko) | 0:6 Mello Synth Bass<br>0:12 Seq Bass |
| 40 | 41 | Violin | Violin | 0:8 Slow violin |
| 41 | 42 | Viola | Viola |  |
| 42 | 43 | Cello | Cello |  |
| 43 | 44 | Contrabass | Controlbass |  |
| 44 | 45 | Tremolo Strings | TremoloStrings | 0:8 Slow tremolo str |
| 45 | 46 | Pizzicato Strings | PizzikatoStrings |  |
| 46 | 47 | Orchestral Harp | OrchestralHarp |  |
| 47 | 48 | Timpani | Timpany |  |
| 48 | 49 | String Ensemble 1 | StringEssemble1 | 0:3 StringEssemble1<br>0:8 Slow strings |
| 49 | 50 | String Ensemble 2 | StringEssemble2 | 0:3 StringEssemble2<br>0:8 Legato Strings |
| 50 | 51 | Synth Strings 1 | SynStrings 1 |  |
| 51 | 52 | Synth Strings 2 | SynString2 (Aladdin) |  |
| 52 | 53 | Choir Aahs | Choir Aahs | 0:3 Choir Aahs<br>0:16 Choir Aahs 2 |
| 53 | 54 | Voice Oohs | Voice |  |
| 54 | 55 | Synth Voice | SynthVoice |  |
| 55 | 56 | Orchestra Hit | OrchestraHit | 0:12 LoFi Hit |
| 56 | 57 | Trumpet | Trumpet (Sonic) | 0:16 Trumpet 2<br>0:17 BriteTrumped |
| 57 | 58 | Trombone | Trombone (Aladdin) |  |
| 58 | 59 | Tuba | Tuba (Aladdin) | 0:16 Tuba 2 |
| 59 | 60 | Muted Trumpet | MutedTrumpet (Sonic) |  |
| 60 | 61 | French Horn | FrenchHorn | 0:6 French Horn Solo |
| 61 | 62 | Brass Section | BrassSection (Greendog) | 0:3 BrassSection (Greendog)<br>0:14 （名前なし） |
| 62 | 63 | Synth Brass 1 | SynBrass1 | 0:12 （名前なし） |
| 63 | 64 | Synth Brass 2 | SynBrass2 |  |
| 64 | 65 | Soprano Sax | SopranoSax |  |
| 65 | 66 | Alto Sax | AltoSax |  |
| 66 | 67 | Tenor Sax | TenorSax |  |
| 67 | 68 | Baritone Sax | BaritoneSax |  |
| 68 | 69 | Oboe | Oboe (Aladdin) |  |
| 69 | 70 | English Horn | EnglishHorn |  |
| 70 | 71 | Bassoon | Bassoon (Aladdin) |  |
| 71 | 72 | Clarinet | Clarinet (Aladdin) |  |
| 72 | 73 | Piccolo | Piccolo (Aladdin) |  |
| 73 | 74 | Flute | Flute |  |
| 74 | 75 | Recorder | Recorder |  |
| 75 | 76 | Pan Flute | PanFlute |  |
| 76 | 77 | Blown Bottle | BottleBlow |  |
| 77 | 78 | Shakuhachi | Shakuhachi (Alisia Dragoon) |  |
| 78 | 79 | Whistle | Whistle (Aladdin) |  |
| 79 | 80 | Ocarina | Ocarina |  |
| 80 | 81 | Lead 1 (square) | LeadSquare | 0:6 Square<br>0:8 LMSquare |
| 81 | 82 | Lead 2 (sawtooth) | LeadSaw | 0:6 Saw<br>0:8 ThickSaw |
| 82 | 83 | Lead 3 (calliope) | LeadCalliope |  |
| 83 | 84 | Lead 4 (chiff) | Lead4Chif (Sonic) |  |
| 84 | 85 | Lead 5 (charang) | Lead5Char (Nineko) |  |
| 85 | 86 | Lead 6 (voice) | LeadVoice |  |
| 86 | 87 | Lead 7 (fifths) | Lead7Fifts (Animatics) | 0:8 Fifth Led Slow |
| 87 | 88 | Lead 8 (bass+lead) | Lead8Bass (GEMS: Analog Solo) | 0:16 Big&Low |
| 88 | 89 | Pad 1 (new age) | Pad1NewAge |  |
| 89 | 90 | Pad 2 (warm) | Pad Warm (Ported from DMX) | 0:16 ThickPad<br>0:17 SoftPad |
| 90 | 91 | Pad 3 (polysynth) | PolySynth |  |
| 91 | 92 | Pad 4 (choir) | PadChoir |  |
| 92 | 93 | Pad 5 (bowed) | Bowed |  |
| 93 | 94 | Pad 6 (metallic) | Metallic |  |
| 94 | 95 | Pad 7 (halo) | PadHalo |  |
| 95 | 96 | Pad 8 (sweep) | Sweep |  |
| 96 | 97 | FX 1 (rain) | FX rain |  |
| 97 | 98 | FX 2 (soundtrack) | FX-SndTrack (ThunderForce IV) |  |
| 98 | 99 | FX 3 (crystal) | FXCrystal (Alisia Dragoon) | 0:12 SynDrum Cmp<br>0:14 Popcorn |
| 99 | 100 | FX 4 (atmosphere) | AtmoSphere (Alisia Dragoon) |  |
| 100 | 101 | FX 5 (brightness) | BrightNess |  |
| 101 | 102 | FX 6 (goblins) | Goblins |  |
| 102 | 103 | FX 7 (echoes) | Echos | 0:8 Echo Pad 2<br>0:14 （名前なし） |
| 103 | 104 | FX 8 (sci-fi) | SciFi |  |
| 104 | 105 | Sitar | Sitar |  |
| 105 | 106 | Banjo | Banjo |  |
| 106 | 107 | Shamisen | Shamisen |  |
| 107 | 108 | Koto | Koto |  |
| 108 | 109 | Kalimba | Kalimba |  |
| 109 | 110 | Bagpipe | BagPipe |  |
| 110 | 111 | Fiddle | Fiddle |  |
| 111 | 112 | Shanai | Shanai (Aladdin) |  |
| 112 | 113 | Tinkle Bell | TinkleBell |  |
| 113 | 114 | Agogo | Agogo |  |
| 114 | 115 | Steel Drums | SteelDrums |  |
| 115 | 116 | Woodblock | WoodBlock |  |
| 116 | 117 | Taiko Drum | Taiko Drum |  |
| 117 | 118 | Melodic Tom | Melodic Tom |  |
| 118 | 119 | Synth Drum | SynDrum (Alisia Dragoon) |  |
| 119 | 120 | Reverse Cymbal | Reverse Cymbell |  |
| 120 | 121 | Guitar Fret Noise | Guitar Fret Noise |  |
| 121 | 122 | Breath Noise | Breath Noise |  |
| 122 | 123 | Seashore | SeaShore |  |
| 123 | 124 | Bird Tweet | BirdTweet |  |
| 124 | 125 | Telephone Ring | Telephone |  |
| 125 | 126 | Helicopter | Helicopter |  |
| 126 | 127 | Applause | Applause |  |
| 127 | 128 | Gunshot | Gunshot |  |

## 3. XG SFX（MSB 64、LSB 0）

Program の意味が GM と異なるので、別の表にする。XG の音色セットでは、ここにない Program は無音になる。

| Program | No. | 音色 |
|--:|--:|---|
| 0 | 1 | （名前なし） |
| 1 | 2 | （名前なし） |
| 3 | 4 | String Slap |
| 16 | 17 | （名前なし） |
| 32 | 33 | Shower |
| 33 | 34 | WIP Thunder |
| 34 | 35 | WIP Wind |
| 35 | 36 | WIP Stream |
| 36 | 37 | Bubble |
| 37 | 38 | （名前なし） |
| 48 | 49 | Dog |
| 49 | 50 | Horse Gallop |
| 50 | 51 | （名前なし） |
| 51 | 52 | （名前なし） |
| 54 | 55 | （名前なし） |
| 55 | 56 | （名前なし） |
| 64 | 65 | Phone Call |
| 65 | 66 | DoorSqek |
| 66 | 67 | DoorSlam |
| 67 | 68 | Scratch C |
| 68 | 69 | （名前なし） |
| 69 | 70 | （名前なし） |
| 70 | 71 | （名前なし） |
| 80 | 81 | Car Engine |
| 81 | 82 | Car Stop |
| 82 | 83 | Car Pass |
| 83 | 84 | Car Crash |
| 84 | 85 | Siren |
| 85 | 86 | Train |
| 86 | 87 | Jetpalne |
| 87 | 88 | Starship |
| 88 | 89 | （名前なし） |
| 89 | 90 | Car Engine |
| 90 | 91 | （名前なし） |
| 96 | 97 | Laughing |
| 97 | 98 | Screaming |
| 98 | 99 | Punch |
| 99 | 100 | Heartbeat |
| 100 | 101 | Footsteps 1 |
| 101 | 102 | Applause |
| 112 | 113 | Machine Gun |
| 113 | 114 | Laser Gun |
| 114 | 115 | Explosion |
| 115 | 116 | Fireworks [need PCM] |
