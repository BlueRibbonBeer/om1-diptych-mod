/* OM-1 Half-Frame Diptych Mod v0.6 — Linker script for E14P. */
SECTIONS {
  .hook_ic    0x610e9069 : { *(.hook_ic) }    /* 6 B: OSD icon getter -> dp_ic_hook */
  .hook_str   0x610e90fe : { *(.hook_str) }   /* 6 B: OSD string getter -> dp_str_hook */
  .hook_crg   0x611bb3eb : { *(.hook_crg) }   /* 6 B: AF spec guard -> dp_spec_hook */
  .hook_crs   0x60061204 : { *(.hook_crs) }   /* 8 B: Store M save guard -> dp_sin_hook */
  .hook_crb   0x6006128f : { *(.hook_crb) }   /* 6 B: Store M buf guard -> dp_sbuf_hook */
  .hook_mes   0x60c9dfef : { *(.hook_mes) }   /* 6 B: read-only entryEXECUTE probe -> dp_exe_obs */
  .hook_wf    0x6004f437 : { *(.hook_wf) }    /* 5 B: IPC send (131105/131106) -> dp_wfopen_hook */
  .text       0x60320000 : { *(.text) *(.text.*) *(.rodata) *(.rodata.*) *(.data) *(.data.*) *(.bss) *(.bss.*) *(COMMON) }
}

ic_get_nz    = 0x610e9073;
str_lang     = 0x610e9115;
str_back     = 0x610e9104;
cr_spec_back = 0x611bb3f1;
cr_sin_back  = 0x6006120c;
cr_sbuf_back  = 0x60061295;
exe_back      = 0x60c9dff5;
wfopen_back   = 0x6004f43c;
fileif_wfopen = 0x608d0772;
fileif_fwrite = 0x608d0250;
fileif_fread  = 0x608d035e;
fileif_fclose = 0x608d01d2;
om_malloc     = 0x60dcdb1f;
om_free       = 0x60dcdb01;
