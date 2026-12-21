/* E14P v36: the sizing pass uses a placeholder; the final link overrides it with -Ttext. */
SECTIONS {
  .hook_mes     0x60c9dfef : { *(.hook_mes) }
  .hook_success 0x60c9e53c : { *(.hook_success) }
  .hook_clean   0x60c9e60e : { *(.hook_clean) }
  .text         0x60320000 : { *(.text) *(.data) *(.bss) }
}

exe_back      = 0x60c9dff5;
success_back  = 0x60c9e542;
clean_back    = 0x60c9e614;
fileif_wfopen = 0x608d0772;
fileif_fwrite = 0x608d0250;
fileif_fclose = 0x608d01d2;
