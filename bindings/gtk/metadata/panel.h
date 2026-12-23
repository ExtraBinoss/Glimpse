#pragma once
#include "../loader/loader.h"
void gp_info_init(void);
void gp_info_file(const GpResult *file);
void gp_info_reset(void);
gboolean gp_info_close(void);
gboolean gp_info_contains(GtkWidget *widget);
