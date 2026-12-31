/* Present registered options in the active language without modifying them. */
#include "../pilot_canvas/localization.h"
#include "i18n/usbssd.h"

typedef struct {
    const char *label;
    const char *const *choices;
} PilotOptionText;

static int option_text_matches(const char *text, const char *en, const char *zh)
{
    return text && (strcmp(text, en) == 0 || strcmp(text, zh) == 0);
}

static const char *const *option_localized_choices(const PilotUiOption *opt,
                                                    const char *const *en,
                                                    const char *const *zh,
                                                    size_t count,
                                                    PilotMenuLang lang)
{
    if (opt->kind != PILOT_UI_OPT_ENUM || !opt->choices || opt->choice_count != count)
        return NULL;
    for (size_t i = 0; i < count; ++i) {
        if (!option_text_matches(opt->choices[i], en[i], zh[i]))
            return opt->choices;
    }
    return lang == PILOT_LANG_ZH ? zh : en;
}

static PilotOptionText pilot_option_text(const char *module, const PilotUiOption *opt)
{
    const PilotMenuLang lang = g_menu_lang;
    PilotOptionText text = {opt->label, NULL};
    if (opt->kind == PILOT_UI_OPT_ENUM)
        text.choices = opt->choices;

#define LABEL(field) \
    if (option_text_matches(opt->label, en->field, zh->field)) \
        return (PilotOptionText){current->field, text.choices}
#define ENUM(field, names) \
    if (option_text_matches(opt->label, en->field, zh->field)) { \
        const char *const *localized = option_localized_choices( \
            opt, en->names, zh->names, sizeof(en->names) / sizeof(en->names[0]), lang); \
        return (PilotOptionText){current->field, localized ? localized : text.choices}; \
    }

    if (strcmp(module, "pilot_canvas.so") == 0) {
        const PilotCanvasStrings *en = &k_canvas_strings[PILOT_LANG_EN];
        const PilotCanvasStrings *zh = &k_canvas_strings[PILOT_LANG_ZH];
        const PilotCanvasStrings *current = &k_canvas_strings[lang];
        if (opt->kind == PILOT_UI_OPT_SUBMENU) {
            LABEL(menu_scope);
            LABEL(menu_fc);
            LABEL(menu_focal);
            LABEL(menu_status);
            LABEL(menu_global);
        }
        ENUM(menu_focus_distance, onoff_choices);
        ENUM(opt_scope_mode, mode_choices);
        ENUM(opt_size, size_choices);
        LABEL(opt_gamma);
        ENUM(opt_wb_calib, wb_choices);
        ENUM(opt_lock_pos, lock_choices);
        ENUM(opt_fc_mode, fc_choices);
        ENUM(opt_focal_mode, focal_choices);
        ENUM(opt_status_show, onoff_choices);
        ENUM(opt_disp_mode, disp_choices);
    }
    if (strcmp(module, "pilot_usbssd.so") == 0) {
        const PilotUsbSsdStrings *en = &k_usbssd_strings[PILOT_LANG_EN];
        const PilotUsbSsdStrings *zh = &k_usbssd_strings[PILOT_LANG_ZH];
        const PilotUsbSsdStrings *current = &k_usbssd_strings[lang];
        LABEL(opt_record);
        LABEL(opt_status);
        LABEL(opt_disk);
        LABEL(opt_transport);
        LABEL(opt_vbus);
        LABEL(opt_bus);
        LABEL(opt_preflight);
        LABEL(opt_host_status);
        LABEL(opt_disk_status);
        LABEL(opt_photo);
        LABEL(opt_slot);
        LABEL(opt_eject);
        LABEL(opt_card1);
        LABEL(opt_card2);
    }
#undef ENUM
#undef LABEL
    return text;
}
