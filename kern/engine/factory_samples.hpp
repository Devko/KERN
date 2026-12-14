// KERN: the factory samples (docs/concept/15-sampler.md SP8, 13-presets.md §3). KERN's own sounds,
// synthesized here from sines, saws and seeded noise: no recording and no third-party or Akai
// content, the same bytes on every run. The storage thread writes them once into
//
//   KERN-DATA/Samples/KERN Factory/
//     Kit/    01 Kick .. 08 Perc          one-shots
//     Keys/   Keys C2, Keys C3, Keys C4   a three-zone multisample (smpl root notes)
//     Pad/    Pad C3                      a sustained pad with a smpl loop
//     Loops/  Beat, Break, Chords, Vox    two bars at 120 BPM each, cue markers at the hits
//
// where they are ordinary files: the sample browser lists them, projects name them by path, the
// player may delete or replace them. The SAMPLER's and LOOP's factory presets name them
// (core/presets_factory.cpp), so a preset loaded on a track with no samples is heard.
//
// 44.1 kHz (ADR-0005), 16-bit mono, about 2.6 MB together. Not real-time: allocates.
#pragma once

namespace kern {

// The folder below Samples/ that holds them ("KERN Factory").
extern const char* const kFactorySampleDir;

int factory_sample_count();
// The i-th file's path below Samples/ ("KERN Factory/Kit/01 Kick.wav"); null out of range.
const char* factory_sample_path(int i);
// The index of a path below Samples/, -1 when it is not a factory file.
int factory_sample_find(const char* path);

// Writes file i under `samples_root` (KERN-DATA/Samples), making its folders. False on an I/O
// error.
bool factory_sample_write(const char* samples_root, int i);
// The first start (no KERN Factory folder under `samples_root` yet): writes every file. Once the
// folder is there nothing is written, so files the player deleted stay deleted (a preset that
// names one writes it again, factory_sample_write). Returns how many it wrote, -1 on an I/O error.
int factory_samples_install(const char* samples_root);

}  // namespace kern
