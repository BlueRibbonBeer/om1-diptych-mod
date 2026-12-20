/* OM-1 Half-Frame Diptych Mod v0.6 — Linker script for E143. */
SECTIONS {
  .hook_ic    0x610dc004 : { *(.hook_ic) }    /* 6 B: OSD icon getter -> dp_ic_hook */
  .hook_str   0x610dc099 : { *(.hook_str) }   /* 6 B: OSD string getter -> dp_str_hook */
  .hook_crg   0x611ac7c5 : { *(.hook_crg) }   /* 6 B: AF spec guard -> dp_spec_hook */
  .hook_crs   0x600605fd : { *(.hook_crs) }   /* 8 B: Store M save guard -> dp_sin_hook */
  .hook_crb   0x60060688 : { *(.hook_crb) }   /* 6 B: Store M buf guard -> dp_sbuf_hook */
  .text       0x60308000 : { *(.text) }       /* relocatable cave in Section 1 */
}

ic_get_nz    = 0x610dc00e;
str_lang     = 0x610dc0b0;
str_back     = 0x610dc09f;
cr_spec_back = 0x611ac7cb;
cr_sin_back  = 0x60060605;
cr_sbuf_back = 0x6006068e;
