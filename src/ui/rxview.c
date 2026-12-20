/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "rxview.h"

#include "i18n.h"

#include <stdio.h>
#include <string.h>

static int permille(float f) { return f <= 0 ? 0 : f >= 1 ? 1000 : (int) (f * 1000); }

void rxview_set(skin_view *v, const osd_rx *r, const char *ids, int detail) {
    skin_str(v, "rx.provider", r ? r->provider : "");
    skin_str(v, "rx.snr", r ? r->snr : "");
    skin_str(v, "rx.signal", r ? r->signal : "");
    skin_int(v, "rx.snr_v", r ? permille(r->snr_frac) : 0);
    skin_int(v, "rx.signal_v", r ? permille(r->signal_frac) : 0);
    skin_int(v, "rx.level", r ? r->level : 0);
    skin_str(v, "rx.quality", r ? r->quality : "");
    char t[96] = "";
    if (r && r->ca_failed) snprintf(t, sizeof(t), "%s", _("NO KEY"));
    else if (r && r->ca[0]) {
        snprintf(t, sizeof(t), "%s", r->ca);
        for (char *p = t; *p; p++)
            if (*p >= 'a' && *p <= 'z') *p = (char) (*p - 'a' + 'A');
    }
    skin_str(v, "rx.ca", t);
    skin_int(v, "rx.ca_failed", r && r->ca_failed);
    char w[160] = "";
    if (r && r->ca[0] && !r->ca_failed)
        snprintf(w, sizeof(w), "%s%s%s", r->ca_time, r->ca_time[0] && r->ca_via[0] ? " \xC2\xB7 " : "", r->ca_via);
    else if (r && r->ca_failed && r->ca_via[0])
        snprintf(w, sizeof(w), "%s", r->ca_via); /* the CA systems the channel offers */
    if (r && r->error[0]) snprintf(w + strlen(w), sizeof(w) - strlen(w), "%stvh: %s", w[0] ? "\n" : "", r->error);
    /* BER/UNC: in the detail view in the quality line */
    if (r && r->errs[0] && !r->error[0] && !detail)
        snprintf(w + strlen(w), sizeof(w) - strlen(w), "%s%s", w[0] ? "\n" : "", r->errs);
    skin_str(v, "rx.via", w);
    skin_str(v, "rx.ids", ids);
}
