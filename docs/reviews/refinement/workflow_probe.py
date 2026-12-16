"""Reproduce the audited controls in an isolated Linux checkout, with synthetic views only."""
from pathlib import Path
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[3]


def insert(file, marker, code):
    source = file.read_text()
    assert source.count(marker) == 1, (file, marker)
    file.write_text(source.replace(marker, code + "\n" + marker))


def run():
    with tempfile.TemporaryDirectory(prefix="kern-workflow-") as work:
        base = Path(work)
        archive = base / "source.tar"
        subprocess.run(["git", "archive", "-o", str(archive), "15e4297", "kern"], cwd=ROOT, check=True)
        subprocess.run(["tar", "xf", str(archive)], cwd=base, check=True)
        tests = base / "kern/tests"
        insert(tests / "test_ui_projects.cpp", "    tap(T.proj_list_w + (th::W - T.proj_list_w) * .25f, projects->rect.b() - T.proj_btn_h * .5f);", r"""
    m.ev.proj_count = 3;
    std::strcpy(m.ev.proj[1].name, "B");
    std::strcpy(m.ev.proj[2].name, "C");
    m.sv.peek = Mode::Menu;
    m.sv.proj_cursor = 1;
    projects->update(f);
    const float dx = th::W - 40, dy = projects->rect.b() - T.proj_btn_h * .5f;
    touch.down(f, &root, 1, dx, dy);
    m.sv.proj_cursor = 2;
    f.now += 1.;
    projects->update(f);
    Command got{};
    UCHECK(shm.ui_to_engine.pop(got) && got.type == Cmd::ProjectDelete && got.a == 2);
    touch.up(f, 1, dx, dy);
    m.ev.recovery = 1;
    for (int i=0; i<80; i++) projects->update(f);
    const float by = projects->rect.y + T.proj_top_h + T.proj_head_h + 18;
    touch.down(f, &root, 1, T.proj_list_w - 3*T.grid_module, by);
    touch.move(f, 1, T.proj_list_w - T.grid_module, by);
    touch.up(f, 1, T.proj_list_w - T.grid_module, by);
    UCHECK(shm.ui_to_engine.pop(got) && got.type == Cmd::ProjectRecover && got.a == 0);
    return;
""")
        insert(tests / "test_ui_setlist.cpp", "    UCHECK(edit.param == kSetEndCut && edit.step == 0);", r"""
    const float rx = T.set_list_w + (th::W - T.set_list_w) * .25f;
    touch.down(f, &root, 1, rx, y);
    m.sv.setlist_cursor = 3;
    f.now += 1.;
    page->update(f);
    Command remove{};
    UCHECK(shm.ui_to_engine.pop(remove) && remove.type == Cmd::SetListRemove && remove.a == 3);
    touch.up(f, 1, rx, y);
    m.sv.setlist_cursor = 0;
    page->update(f);
    const float gy = y - 2*T.set_btn_h;
    touch.down(f, &root, 1, rx, gy);
    m.sv.setlist_cursor = 4;
    page->update(f);
    touch.up(f, 1, rx, gy);
    UCHECK(shm.ui_to_engine.pop(remove) && remove.type == Cmd::SetListGo && remove.a == 4);
""")
        insert(tests / "test_surface_browse_samples.cpp", "void test_expansion() {", r"""
void test_hidden_assign() {
    Rig r;
    r.open(0);
    r.list("", {"A.xpm", "B.xpm"});
    r.v->sample[0].flags = r.v->sample[1].flags = kSampleEntryKit;
    r.v->xp_filter = 4;
    r.v->xpm_preview = r.v->playing = 1;
    r.sync();
    r.tap(Control::JogPush);
    const auto* c = r.last(Cmd::SampleAssign);
    CHECK(c && c->param == 0 && c->step == 0 && c->a == -1);

}
""")
        insert(tests / "test_surface_browse_samples.cpp", "    test_expansion();", "    test_hidden_assign();")
        insert(tests / "test_engine_expansion.cpp", "    // A keygroup above the usual bass register. Switching sounds keeps the rhythm.", r"""
    e->command(cmd(Cmd::Undo));
    serve();
    // Same-program kit recall left the new pad settings after undo.
    CHECK(loaded.xpm_swap == 80 && loaded.xpm_mix[0] == 4 && loaded.xpm_shape[0] == 65);
    e->command(cmd(Cmd::Redo));
    serve();
""")
        build = base / "out"
        bins = [build / "tests" / name for name in
                ("test_ui_projects", "test_ui_setlist", "test_surface_browse_samples", "test_engine_expansion")]
        subprocess.run(["make", "-j4", "SDL3_LIBS=", "PLAT_ENGINE=", f"BUILD={build}", *bins],
                       cwd=base / "kern", check=True, stdout=subprocess.DEVNULL)
        for binary in bins:
            subprocess.run([binary], check=True)


if __name__ == "__main__":
    run()
