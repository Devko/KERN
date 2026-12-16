// Write sparse overrides for KERN's existing panel renderer. No assets or layout changes.
const fs=require('node:fs'),path=require('node:path')
for (const t of require('./palettes.js')) {
 const sets={
 bg:'bg overlay_scrim well header_top header_bottom surface stop_bg badge_off pill_off step_off ground_hi slab_hi slab_lo ink rec_badge',
 well:'scope_bg qlink_cell surface_alt lane_tint field',
 panel:'panel cell chip track_off progress_bg cpu_bg meter_bg ring_track pattern_cell recess step_cell step_bg_0 key_bg raised menu_bg sheet_bg callout_bg float_hi float_lo',
 hi:'surface_hi row_hi cell_held step_bg_1 row_focus field_beat qlink_cell_hi band toggle_on',
 line:'line groove bank_frame grid_line plot_grid plot_zero rule rule_faint',
 dim:'tick step_cur step_bg_2',sub:'text3 faint badge_off_text',label:'text2 progress send_b key_white',
 text:'text tempo light invert control fill mode_select_bg knob_master knob_note knob_tempo knob_click viz.bar',
 red:'rec clip mode_delete_bg knob_rec',play:'ok play play_bg',queue:'queue warn',blue:'cyan scene_a',xy:'xy scene_b knob_perform'
 }
 const entries=Object.entries(sets).flatMap(([key,names])=>names.split(' ').map(k=>'colour.'+k+' = '+t[key]))
 const light=t.id==='ivory'
 entries.push('colour.id.chroma = '+(t.id==='signal'?'.85':'.60'),'colour.id.light_min = '+(light?'.30':'.64'),'colour.id.light_max = '+(light?'.38':'.77'))
 for(const [key,n] of [[7,10],[9,12],[10,13],[11,14],[12,14],[13,15],[14,15]])entries.push('type.size.'+key+' = '+n)
 fs.writeFileSync(path.join(__dirname,t.id+'.theme'),['# KERN study / '+t.name+' / desktop only',...entries,''].join('\n'))
}
