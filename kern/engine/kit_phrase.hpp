#pragma once
#include "../core/scales.hpp"

namespace kern {
struct KitPhraseStep {
    int mask = 0, n = 0, notes[3]{}, velocity = 100, gate = 18, ticks = 24, length = 16;
};
// The drum bits stand for the first four populated pads. Pitched phrases follow
// the project's harmony, then the player fits each note to the mapped octaves.
inline KitPhraseStep kit_phrase(int pattern, int step, bool keys, int root, int scale) {
    KitPhraseStep s;
    if (step < 0 || step >= 16) return s;
    if (!keys) {
        constexpr int rhythm[][16] = {
            {1,0,4,0,2,0,4,0,1,0,8,0,2,0,4,0},
            {1,0,4,0,3,0,8,0,1,0,4,0,3,0,8,4},
            {5,0,4,0,2,4,1,0,4,1,8,0,2,0,4,2},
            {5,0,4,1,2,0,4,0,4,0,1,0,2,4,8,0}
        };
        const int row = pattern >= 1 && pattern <= 3 ? pattern : 0;
        s.mask = rhythm[row][step];
        s.velocity = step%4 == 0 ? 111 : step%2 ? 68 : 84;
        if (row == 3) s.ticks = step%2 ? 20 : 28;
        return s;
    }
    const int kind = pattern >= 4 && pattern <= 6 ? pattern : 4;
    constexpr int degrees[][8] = {{0,5,3,4}, {0,0,4,0,5,5,3,4}, {0,1,2,4,5,4,2,1}};
    const int key = harmony_scale(scale);
    const int base = (kind == 5 ? 36 : 60) + root;
    s.length = kind == 4 ? 4 : 8;
    if (step >= s.length) return s;
    s.n = kind == 4 ? 3 : 1;
    s.gate = kind == 4 ? 84 : kind == 5 ? 30 : 42;
    s.ticks = kind == 4 ? 96 : 48;
    s.velocity = kind == 4 ? 77 : step%2 ? 84 : 106;
    for (int i=0;i<s.n;++i) s.notes[i] = key_move(root,key,base,degrees[kind-4][step]+2*i);
    return s;
}
} // namespace kern
