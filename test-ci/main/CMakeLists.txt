idf_component_register(SRCS "../../main/hb_exact_display.c" "../../main/images/fonts/hb_exact_hashrate.c" "../../main/images/fonts/hb_exact_stats.c" "../../main/images/fonts/hb_exact_footer.c" "../../test/main/test_hb_exact_fonts.c" "unit_test_all.c" "../../test/main/test_ota_security.c" "../../test/main/test_headless_boot.c" "../../test/main/test_http_auth.c"
                    INCLUDE_DIRS "."
                    PRIV_INCLUDE_DIRS "../../main" "../../main/tasks" "../../main/http_server"
                    WHOLE_ARCHIVE)
