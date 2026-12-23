#pragma once
#include "../../../pkg/liquid-glass/gtk/pager.h"

static LgPager pager;
static void pdf_jump(int index, gpointer data);

static void pdf_controls_init(GtkWidget *overlay) {
    lg_pager_init(&pager,pdf_jump,NULL);
    gp_glass_nested(pager.prev);
    gp_glass_nested(pager.next);
    GtkWidget *box = gtk_widget_get_parent(W("zoom_out_button"));
    gtk_box_prepend(GTK_BOX(box),pager.box);
    gtk_overlay_add_overlay(GTK_OVERLAY(overlay),pager.bar);
    lg_pager_set(&pager,0,0);
}


// Keep just the displayed page and its neighbours. Only one task can touch
// a Poppler document at a time. The task owns its document until completion.
typedef struct {
    GObject *document;
    GdkTexture *(*render)(GObject *,int,GCancellable *);
    int index;
} PdfRequest;

static struct {
    const GpResult *source;
    GCancellable *busy;
    GdkTexture *before, *after;
    int index, target;
    gboolean before_failed, after_failed;
    double offset;
} pdf;

static void pdf_reset(void) {
    if (pdf.busy) g_cancellable_cancel(pdf.busy);
    g_clear_object(&pdf.busy);
    g_clear_object(&pdf.before);
    g_clear_object(&pdf.after);
    memset(&pdf,0,sizeof pdf);
    pdf.target = -1;
    lg_pager_set(&pager,0,0);
}

static void pdf_request_free(gpointer data) {
    PdfRequest *request = data;
    g_object_unref(request->document);
    g_free(request);
}
static void pdf_worker(GTask *task,gpointer source,gpointer data,GCancellable *cancel) {
    PdfRequest *request = data;
    GdkTexture *page = request->render(request->document,request->index,cancel);
    g_task_return_pointer(task,page,g_object_unref);
}

static void pdf_prefetch(void);
static void pdf_move(double delta);
static void pdf_label(void) {
    lg_pager_set(&pager,pdf.target >= 0 ? pdf.target : pdf.index,pdf.source->pages);
}

static void pdf_jump(int index, gpointer data) {
    (void)data;
    if (!pdf.source || index < 0 || index >= pdf.source->pages) return;
    pdf.target = -1;
    if (index == pdf.index) pdf_move(-pdf.offset);
    else if (index == pdf.index+1 && pdf.after) gp_pdf_step(1);
    else if (index == pdf.index-1 && pdf.before) gp_pdf_step(-1);
    else {
        // Coalesce rapid scrubbing to the latest destination. The current
        // worker must release the document before another render starts.
        pdf.target = index;
        pdf_prefetch();
    }
    pdf_label();
}

static void pdf_ready(GObject *source,GAsyncResult *result,gpointer data) {
    GTask *task = G_TASK(result);
    if (pdf.busy != g_task_get_cancellable(task)) return;
    g_clear_object(&pdf.busy);
    PdfRequest *request = g_task_get_task_data(task);
    g_autoptr(GdkTexture) page = g_task_propagate_pointer(task,NULL);
    gboolean jump = request->index == pdf.target;
    if (jump) {
        pdf.target = -1;
        if (page) {
            g_clear_object(&pdf.before);
            g_clear_object(&pdf.after);
            if (request->index == pdf.index+1) pdf.before = image;
            else if (request->index == pdf.index-1) pdf.after = image;
            else g_clear_object(&image);
            image = g_steal_pointer(&page);
            pdf.index = request->index;
            pdf.before_failed = pdf.after_failed = FALSE;
            pdf.offset = 0;
            gp_emit(RESIZE);
        } else gtk_widget_error_bell(pager.entry);
        pdf_label();
    } else if (request->index == pdf.index+1) {
        pdf.after_failed = !page;
        pdf.after = g_steal_pointer(&page);
    } else if (request->index == pdf.index-1) {
        pdf.before_failed = !page;
        pdf.before = g_steal_pointer(&page);
    }
    if (pdf.before_failed || pdf.after_failed) pdf_label();
    // A prefetched neighbour entirely outside the viewport changes no
    // visible pixels. Avoid a second canvas paint and glass pass in that case.
    double edge = scale * gdk_texture_get_height(image) * .5 + 14.;
    double half = gtk_widget_get_height(canvas) * .5;
    double shift = dy - pdf.offset;
    gboolean intersects = request->index > pdf.index ? edge + shift < half : edge - shift < half;
    if (jump || intersects || pdf.before_failed || pdf.after_failed) pdf_move(0);
    pdf_prefetch();
}

static void pdf_prefetch(void) {
    if (pdf.busy || !pdf.source) return;
    int index;
    if (pdf.target >= 0) index = pdf.target;
    else if (pdf.index+1 < pdf.source->pages && !pdf.after && !pdf.after_failed) index = pdf.index+1;
    else if (pdf.index && !pdf.before && !pdf.before_failed) index = pdf.index-1;
    else return;
    PdfRequest *request = g_new(PdfRequest,1);
    *request = (PdfRequest){g_object_ref(pdf.source->pdf),pdf.source->render_page,index};
    pdf.busy = g_cancellable_new();
    g_autoptr(GTask) task = g_task_new(NULL,pdf.busy,pdf_ready,NULL);
    g_task_set_task_data(task,request,pdf_request_free);
    g_task_run_in_thread(task,pdf_worker);
}

void gp_canvas_pdf(const GpResult *file) {
    if (!file->pdf || file->pages < 2 || !file->render_page || !image) return;
    gtk_event_controller_scroll_set_flags(GTK_EVENT_CONTROLLER_SCROLL(pdf_wheel),
        GTK_EVENT_CONTROLLER_SCROLL_VERTICAL);
    pdf.source = file;
    pdf_label();
    pdf_prefetch();
}

static double pdf_gap(GdkTexture *other) {
    return 14. + scale*.5*(gdk_texture_get_height(image)+gdk_texture_get_height(other));
}

static void pdf_move(double delta) {
    if (!pdf.source || !image || scale <= 0) return;
    if (delta && pdf.target >= 0) {
        pdf.target = -1;
        pdf_label();
    }
    pdf.offset += delta;
    int direction = pdf.offset > 0 ? 1 : -1;
    GdkTexture **next = direction > 0 ? &pdf.after : &pdf.before;
    GdkTexture **previous = direction > 0 ? &pdf.before : &pdf.after;
    if (*next && fabs(pdf.offset) >= scale*.5*gdk_texture_get_height(image)+7) {
        pdf.offset -= direction*pdf_gap(*next);
        g_clear_object(previous);
        *previous = image;
        image = g_steal_pointer(next);
        pdf.index += direction;
        pdf.before_failed = pdf.after_failed = FALSE;
        pdf_label();
        pdf_prefetch();
        gp_emit(RESIZE);
    }
    double height = scale*gdk_texture_get_height(image);
    double limit = MAX(0.,(height-gtk_widget_get_height(canvas))*.5);
    double low = pdf.index && !pdf.before_failed ? height*.5+7 : limit;
    double high = pdf.index+1 < pdf.source->pages && !pdf.after_failed ? height*.5+7 : limit;
    pdf.offset = CLAMP(pdf.offset,-low,high);
    gtk_widget_queue_draw(canvas);
    // Never alternate the title and zoom lens across different scroll positions.
    gp_glass_invalidate();
}

gboolean gp_pdf_step(int direction) {
    if (!pdf.source || scale <= 0) return FALSE;
    if (pdf.target >= 0) {
        pdf_jump(pdf.target+direction,NULL);
        return TRUE;
    }
    if ((direction > 0 && pdf.index+1 >= pdf.source->pages) || (direction < 0 && !pdf.index))
        return TRUE;
    GdkTexture *page = direction > 0 ? pdf.after : pdf.before;
    if (!page) {
        pdf_jump(pdf.index+direction,NULL);
        return TRUE;
    }
    double distance = pdf_gap(page);
    pdf_move(direction*distance-pdf.offset);
    return TRUE;
}
