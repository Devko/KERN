/* A qemu-arm plugin: counts executed instructions and a rough Cortex-A17 issue cost.
 * Weights: NEON on q registers 2 (the A17's NEON datapath is 64 bits wide: one q op every 2 cycles,
 * measured on the Force by SubWerk, docs/PERFORMANCE.md), VFP divide and square root 14 (f32) or
 * 28 (f64) (divider accepts one every ~14 cycles, same source), everything else 1. A proxy for
 * ranking builds, not a cycle count: no latencies, stalls, dual issue or cache.
 * Prints "insns N cost C div D" at exit. Build: gcc -shared -fPIC -I<qemu>/include/qemu cost.c */
#include <glib.h>
#include <stdio.h>
#include <string.h>
#include <qemu-plugin.h>

QEMU_PLUGIN_EXPORT int qemu_plugin_version = QEMU_PLUGIN_VERSION;

static struct qemu_plugin_scoreboard *sb_insn, *sb_cost, *sb_div;

static int weight(const char *d, int *is_div) {
    *is_div = 0;
    if (strncmp(d, "vdiv.f64", 8) == 0 || strncmp(d, "vsqrt.f64", 9) == 0) { *is_div = 1; return 28; }
    if (strncmp(d, "vdiv", 4) == 0 || strncmp(d, "vsqrt", 5) == 0) { *is_div = 1; return 14; }
    if (d[0] == 'v' && strncmp(d, "vldm", 4) && strncmp(d, "vstm", 4) && strncmp(d, "vpush", 5) &&
        strncmp(d, "vpop", 4) && strncmp(d, "vld1", 4) && strncmp(d, "vst1", 4) && strncmp(d, "vld2", 4) &&
        strncmp(d, "vst2", 4)) {
        /* a q register operand: " q" or ",q" after the mnemonic */
        const char *ops = strchr(d, ' ');
        if (ops && (strstr(ops, " q") || strstr(ops, ",q"))) return 2;
    }
    return 1;
}

static void tb_trans(qemu_plugin_id_t id, struct qemu_plugin_tb *tb) {
    size_t n = qemu_plugin_tb_n_insns(tb);
    for (size_t i = 0; i < n; i++) {
        struct qemu_plugin_insn *insn = qemu_plugin_tb_get_insn(tb, i);
        char *d = qemu_plugin_insn_disas(insn);
        int is_div;
        int w = weight(d ? d : "", &is_div);
        g_free(d);
        qemu_plugin_register_vcpu_insn_exec_inline_per_vcpu(insn, QEMU_PLUGIN_INLINE_ADD_U64,
            qemu_plugin_scoreboard_u64(sb_insn), 1);
        qemu_plugin_register_vcpu_insn_exec_inline_per_vcpu(insn, QEMU_PLUGIN_INLINE_ADD_U64,
            qemu_plugin_scoreboard_u64(sb_cost), (uint64_t)w);
        if (is_div)
            qemu_plugin_register_vcpu_insn_exec_inline_per_vcpu(insn, QEMU_PLUGIN_INLINE_ADD_U64,
                qemu_plugin_scoreboard_u64(sb_div), 1);
    }
}

static void at_exit(qemu_plugin_id_t id, void *p) {
    char buf[160];
    snprintf(buf, sizeof buf, "insns %llu cost %llu div %llu\n",
             (unsigned long long)qemu_plugin_u64_sum(qemu_plugin_scoreboard_u64(sb_insn)),
             (unsigned long long)qemu_plugin_u64_sum(qemu_plugin_scoreboard_u64(sb_cost)),
             (unsigned long long)qemu_plugin_u64_sum(qemu_plugin_scoreboard_u64(sb_div)));
    qemu_plugin_outs(buf);
}

QEMU_PLUGIN_EXPORT int qemu_plugin_install(qemu_plugin_id_t id, const qemu_info_t *info, int argc, char **argv) {
    sb_insn = qemu_plugin_scoreboard_new(sizeof(uint64_t));
    sb_cost = qemu_plugin_scoreboard_new(sizeof(uint64_t));
    sb_div = qemu_plugin_scoreboard_new(sizeof(uint64_t));
    qemu_plugin_register_vcpu_tb_trans_cb(id, tb_trans);
    qemu_plugin_register_atexit_cb(id, at_exit, NULL);
    return 0;
}
