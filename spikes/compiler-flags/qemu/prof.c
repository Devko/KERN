/* qemu-arm plugin: executed instructions per translation block, dumped at exit as "pc n_insns execs"
 * (to the file named by the plugin argument out=FILE). A flat profile: map pcs to symbols with nm. */
#include <glib.h>
#include <stdio.h>
#include <string.h>
#include <qemu-plugin.h>
QEMU_PLUGIN_EXPORT int qemu_plugin_version = QEMU_PLUGIN_VERSION;
typedef struct { uint64_t pc, n, execs; } Tb;
static GPtrArray *tbs;
static GMutex lock;
static const char *out = "prof.txt";
static void exec_cb(unsigned int vcpu, void *u) { ((Tb *)u)->execs++; }
static void tb_trans(qemu_plugin_id_t id, struct qemu_plugin_tb *tb) {
    Tb *t = g_new0(Tb, 1);
    t->pc = qemu_plugin_tb_vaddr(tb);
    t->n = qemu_plugin_tb_n_insns(tb);
    g_mutex_lock(&lock); g_ptr_array_add(tbs, t); g_mutex_unlock(&lock);
    qemu_plugin_register_vcpu_tb_exec_cb(tb, exec_cb, QEMU_PLUGIN_CB_NO_REGS, t);
}
static void at_exit(qemu_plugin_id_t id, void *p) {
    FILE *f = fopen(out, "w");
    for (guint i = 0; i < tbs->len; i++) {
        Tb *t = g_ptr_array_index(tbs, i);
        if (t->execs) fprintf(f, "%llx %llu %llu\n", (unsigned long long)t->pc, (unsigned long long)t->n, (unsigned long long)t->execs);
    }
    fclose(f);
}
QEMU_PLUGIN_EXPORT int qemu_plugin_install(qemu_plugin_id_t id, const qemu_info_t *info, int argc, char **argv) {
    for (int i = 0; i < argc; i++) if (strncmp(argv[i], "out=", 4) == 0) out = g_strdup(argv[i] + 4);
    tbs = g_ptr_array_new();
    qemu_plugin_register_vcpu_tb_trans_cb(id, tb_trans);
    qemu_plugin_register_atexit_cb(id, at_exit, NULL);
    return 0;
}
