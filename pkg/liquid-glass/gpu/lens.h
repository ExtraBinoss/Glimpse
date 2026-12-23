#pragma once
#include <gtk/gtk.h>
#include <epoxy/gl.h>
#include "button.h"
#include "panel.h"

// One cache per GtkGLArea, owned by its GL context. The reusable texture grows
// to the largest control. Each copy contains only the visible control bounds.
typedef struct {
    GLuint program, vao, texture;
    GLint bounds, patch, corner, rail, thumb, button, lift, opacity, detail;
    int width, height;
    gboolean failed, traced;
} GpGlass;

static const char gp_glass_vertex[] =
    "#version 330 core\n"
    "void main() {"
    "  vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);"
    "  gl_Position = vec4(p*2.-1.,0.,1.);"
    "}";

// GtkRange owns placement, interaction and accessibility. These are only
// the dimensions of the optical cap, in GTK logical pixels.
typedef struct {
    GtkWidget *scale;
    float width, height, lift;
} GpGlassThumb;

// Mirror ../lens.blood in framebuffer coordinates (Y up).
static const char gp_glass_fragment[] =
    "#version 330 core\n"
    "uniform sampler2D backdrop;"
    "uniform vec4 bounds, region;"
    "uniform float corner, button, opacity, detail;"
    "out vec4 color;"
    "vec4 samplePatch(vec2 p) {"
    "  vec2 uv = clamp(p-region.xy, vec2(.5), region.zw-.5);"
    "  return texture(backdrop,uv/vec2(textureSize(backdrop,0)));"
    "}"
    "vec3 base(vec2 p) {"
    "  vec4 c = samplePatch(p);"
    // Resolve transparent samples against the host backdrop.
    "  return c.rgb + (1.-c.a)*vec3(.77);"
    "}"
#include "thumb.glsl.h"
    "void main() {"
    "  vec2 p = gl_FragCoord.xy;"
    "  vec2 q = p-bounds.xy-.5*bounds.zw;"
    "  float radius = min(corner,.5*min(bounds.z,bounds.w));"
    "  vec2 axis = .5*bounds.zw-radius;"
    "  vec2 d = q-clamp(q,-axis,axis);"
    "  float edge = radius-length(d);"
    "  if (edge < -.5) discard;"
    "  float slope = clamp(1.-edge/(radius*.56),0.,1.);"
    "  vec3 n = vec3(d/max(length(d),.001)*slope, sqrt(max(1.-slope*slope,0.)));"
    // Project the ray from air through glass of index 1.5 onto the backdrop.
    "  vec3 ray = refract(vec3(0.,0.,-1.),n,1./1.5);"
    "  vec2 at = p + .93*radius*ray.xy/(-ray.z);"
    "  vec2 split = n.xy*.74*pow(slope,4.);"
    "  vec3 c = base(at);"
    "  if (slope > 0.) {"
    "    c.r = base(at+split).r;"
    "    c.b = base(at-split).b;"
    "  } else {"
    "    vec2 k = vec2(corner < 500. ? 2.4 : .95);"
    "    c = .72*c + .07*(base(at+k)+base(at-k)+base(at+vec2(k.x,-k.y))+base(at+vec2(-k.x,k.y)));"
    "  }"
    "  float fresnel = .04+.96*pow(1.-n.z,5.);"
    "  float rim = clamp(radius*.058+.55-edge,0.,1.);"
    "  float key = pow(max(dot(n,vec3(-.49,.73,.476)),0.),16.);"
    "  float fill = pow(max(dot(n,vec3(.58,-.69,.433)),0.),16.);"
    "  float shine = .025+.065*pow(clamp(.5+q.y/bounds.w,0.,1.),2.)"
    "    + .43*fresnel+rim*(.23+.085*n.y)+.65*key+.42*fill+.085*slope*slope;"
    "  if (button>0.) {"
    "    c = mix(c,vec3(1.,.945,.94),button);"
    "    shine *= 1.65;"
    "  } else {"
    "  c *= .64-.33*dot(c,vec3(.21,.72,.07));"
    "  c += vec3(.067,.052,.061);"
    "  }"
    "  c = mix(c,vec3(1.,.977,.962),clamp(shine*.43,0.,1.));"
    "  if (rail.w>0. && abs(p.y-rail.z)<23.*rail.w && p.x>rail.x-32.*rail.w && p.x<rail.y+32.*rail.w)"
    "    c = mix(c,slider(c,p),detail);"
    "  color = mix(samplePatch(p),vec4(c,1.),opacity*smoothstep(-.5,.5,edge));"
    "}";

static void gp_glass_release(GpGlass *g) {
    if (g->texture) glDeleteTextures(1,&g->texture);
    if (g->vao) glDeleteVertexArrays(1,&g->vao);
    if (g->program) glDeleteProgram(g->program);
    *g=(GpGlass){0};
}

static gboolean gp_glass_compile(GLuint program, GLenum kind, const char *src) {
    GLuint shader=glCreateShader(kind);
    glShaderSource(shader,1,&src,NULL);
    glCompileShader(shader);
    GLint ok;
    glGetShaderiv(shader,GL_COMPILE_STATUS,&ok);
    if (ok) glAttachShader(program,shader);
    else {
        char log[1024]={0};
        glGetShaderInfoLog(shader,sizeof log,NULL,log);
        g_debug("Glimpse glass: %s",log);
    }
    glDeleteShader(shader);
    return ok;
}

static gboolean gp_glass_init_gpu(GpGlass *g) {
    if (g->failed) return FALSE;
    if (g->program) return TRUE;
    g->program=glCreateProgram();
    GLint ok=GL_FALSE;
    if (gp_glass_compile(g->program,GL_VERTEX_SHADER,gp_glass_vertex) &&
        gp_glass_compile(g->program,GL_FRAGMENT_SHADER,gp_glass_fragment)) {
        glLinkProgram(g->program);
        glGetProgramiv(g->program,GL_LINK_STATUS,&ok);
    }
    if (!ok) {
        gp_glass_release(g);
        g->failed=TRUE;
        return FALSE;
    }
    g->lift=glGetUniformLocation(g->program,"lift");
    g->button=glGetUniformLocation(g->program,"button");
    g->rail=glGetUniformLocation(g->program,"rail");
    g->thumb=glGetUniformLocation(g->program,"thumb");
    g->detail=glGetUniformLocation(g->program,"detail");
    g->opacity=glGetUniformLocation(g->program,"opacity");
    g->corner=glGetUniformLocation(g->program,"corner");
    g->bounds=glGetUniformLocation(g->program,"bounds");
    g->patch=glGetUniformLocation(g->program,"region");
    glGenVertexArrays(1,&g->vao);
    glGenTextures(1,&g->texture);
    return TRUE;
}

static void gp_glass_track(GpGlass *g, GtkWidget *area, GtkWidget *lens,
                           const GLint vp[4], float sx, float sy) {
    glUniform4f(g->rail,0,0,0,0);
    GpGlassThumb *t = g_object_get_data(G_OBJECT(lens),"gp-thumb");
    if (!t || !gtk_widget_get_mapped(t->scale)) return;
    GtkRange *range = GTK_RANGE(t->scale);
    GdkRectangle rect;
    int a, b;
    gtk_range_get_range_rect(range,&rect);
    gtk_range_get_slider_range(range,&a,&b);
    graphene_point_t at, point = GRAPHENE_POINT_INIT(rect.x,rect.y+rect.height*.5f);
    if (rect.width < 5 || !gtk_widget_compute_point(t->scale,area,&point,&at)) return;
    // A scrollable panel clips its GTK descendants. Clip the optical track
    // too, without changing the external transport bar.
    GtkWidget *scroll = gtk_widget_get_ancestor(t->scale,GTK_TYPE_SCROLLED_WINDOW);
    graphene_rect_t clip;
    if (scroll && gtk_widget_compute_bounds(scroll,area,&clip) &&
        (at.y < clip.origin.y || at.y >= clip.origin.y+clip.size.height)) return;
    float left=vp[0]+at.x*sx, right=left+rect.width*sx;
    float centre=vp[1]+vp[3]-at.y*sy;
    float x=left+(.5f*(a+b)-rect.x)*sx;
    gboolean rtl=gtk_range_get_flippable(range) && gtk_widget_get_direction(t->scale)==GTK_TEXT_DIR_RTL;
    glUniform4f(g->rail,left,right,centre,sy);
    glUniform1f(g->lift,t->lift*sy);
    glUniform4f(g->thumb,x,MAX(t->width*sx,t->height*sy),t->height*sy,
                rtl != gtk_range_get_inverted(range) ? -1.f : 1.f);
    gtk_widget_add_css_class(t->scale,"gp-liquid");
}

// Child lenses and the rail follow the same visibility curve as the labels.
// GtkStack translates its pages in the snapshot, so use the animated page
// opacity too. Do not wait for the spring to settle to draw the optics.
static float gp_glass_detail(GtkWidget *panel) {
    if (!GTK_IS_STACK(panel)) return 1.f;
    GtkWidget *page = gtk_stack_get_visible_child(GTK_STACK(panel));
    return gtk_widget_get_opacity(panel) * (page ? gtk_widget_get_opacity(page) : 1.);
}

static gboolean gp_glass_patch(GpGlass *g, GtkWidget *area, GtkWidget *lens, const GLint vp[4]) {
    graphene_rect_t rect;
    if (!lens || !gtk_widget_get_mapped(lens)) return FALSE;
    LgButton *button = g_object_get_data(G_OBJECT(lens), "lg-button");
    float visibility = button && gtk_widget_has_css_class(lens, "lg-nested")
        ? CLAMP(button->visibility, 0.f, 1.f) : 1.f;
    if (visibility < .001f || !gtk_widget_compute_bounds(lens,area,&rect))
        return FALSE;
    LgPanel *morph = g_object_get_data(G_OBJECT(lens),"lg-morph");
    float opacity = visibility * lg_panel_bounds(morph,area,&rect);
    if (gtk_widget_has_css_class(lens,"gp-glass-button")) {
        GtkWidget *stack = gtk_widget_get_ancestor(lens,GTK_TYPE_STACK);
        if (stack && gtk_widget_has_css_class(stack,"lg-choices"))
            opacity *= gp_glass_detail(stack);
    }
    if (opacity < .001f) return FALSE;

    float sx=(float)vp[2]/gtk_widget_get_width(area), sy=(float)vp[3]/gtk_widget_get_height(area);
    float w=rect.size.width*sx, h=rect.size.height*sy;
    float x=vp[0]+rect.origin.x*sx, y=vp[1]+vp[3]-rect.origin.y*sy-h;
    if (w<2 || h<2) return FALSE;
    int left=MAX(vp[0],(int)x), bottom=MAX(vp[1],(int)y);
    int width=MIN(vp[0]+vp[2],(int)(x+w+.999f))-left;
    int height=MIN(vp[1]+vp[3],(int)(y+h+.999f))-bottom;
    // A scrollable list can have many more rows than fit in the viewport.
    // The full lens still determines curvature. Only copy its visible strip.
    if (gtk_widget_has_css_class(lens,"gp-glass-button")) {
        GtkWidget *scroll = gtk_widget_get_ancestor(lens,GTK_TYPE_SCROLLED_WINDOW);
        graphene_rect_t clip;
        if (scroll && gtk_widget_compute_bounds(scroll,area,&clip)) {
            int right = MIN(left+width, vp[0]+(int)((clip.origin.x+clip.size.width)*sx));
            int top = MIN(bottom+height, vp[1]+vp[3]-(int)(clip.origin.y*sy));
            left = MAX(left, vp[0]+(int)(clip.origin.x*sx));
            bottom = MAX(bottom, vp[1]+vp[3]-(int)((clip.origin.y+clip.size.height)*sy));
            width = right-left;
            height = top-bottom;
        }
    }
    if (width<1 || height<1) return FALSE;
    glUniform1f(g->opacity,opacity);
    if (width>g->width || height>g->height) {
        g->width=MAX(g->width,width);
        g->height=MAX(g->height,height);
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,g->width,g->height,0,GL_RGBA,GL_UNSIGNED_BYTE,NULL);
    }
    glCopyTexSubImage2D(GL_TEXTURE_2D,0,0,0,left,bottom,width,height);
    glScissor(left,bottom,width,height);
    float tint=0;
    if (button) {
        float a = CLAMP(button->amount,-1.12f,1.12f);
        float pressure = MAX(0.f,-a), hot = MAX(0.f,a);
        float dx = (.05f - .0165f*hot - .045f*pressure)*MIN(w,h);
        float dy = (.05f - .011f*hot - .045f*pressure)*h;
        x += dx; y += dy; w -= 2*dx; h -= 2*dy;
        // Keep the material steady through the press spring's zero crossing.
        tint = .048f + .032f*hot + .012f*pressure;
    }
    glUniform1f(g->button,tint);
    glUniform1f(g->detail,gp_glass_detail(lens));
    gp_glass_track(g,area,lens,vp,sx,sy);
    glUniform1f(g->corner, gtk_widget_has_css_class(lens,"gp-settings") ? 26.f*sx : 4096.f);
    glUniform4f(g->bounds,x,y,w,h);
    glUniform4f(g->patch,left,bottom,width,height);
    glDrawArrays(GL_TRIANGLES,0,3);
    return TRUE;
}

// A small second pass refracts the panel already drawn beneath the controls.
// Limit traversal to the public container and its row boxes, never popovers.
static void gp_glass_buttons(GpGlass *g, GtkWidget *area, GtkWidget *box, const GLint vp[4]) {
    if (!box || !gtk_widget_get_mapped(box)) return;
    if (GTK_IS_STACK(box)) {
        gp_glass_buttons(g,area,gtk_stack_get_visible_child(GTK_STACK(box)),vp);
        return;
    }
    if (GTK_IS_SCROLLED_WINDOW(box)) {
        gp_glass_buttons(g,area,gtk_scrolled_window_get_child(GTK_SCROLLED_WINDOW(box)),vp);
        return;
    }
    for (GtkWidget *child=gtk_widget_get_first_child(box);child;child=gtk_widget_get_next_sibling(child)) {
        if (gtk_widget_has_css_class(child,"gp-glass-button")) gp_glass_patch(g,area,child,vp);
        else if (GTK_IS_BOX(child) || GTK_IS_VIEWPORT(child) || GTK_IS_SCROLLED_WINDOW(child)) gp_glass_buttons(g,area,child,vp);
    }
}

static void gp_glass_draw(GpGlass *g, GtkWidget *area, GtkWidget *bar) {
    if (!gtk_widget_get_width(area) || !gtk_widget_get_height(area) || !gp_glass_init_gpu(g))
        return;
    GtkRoot *root=gtk_widget_get_root(area);
    GPtrArray *lenses=root ? g_object_get_data(G_OBJECT(root),"lg-surfaces") : NULL;
    GLint vp[4], scissor[4], current, vao, active, tex, sampler, unpack, draw, read;
    glGetIntegerv(GL_VIEWPORT,vp);
    glGetIntegerv(GL_SCISSOR_BOX,scissor);
    glGetIntegerv(GL_CURRENT_PROGRAM,&current);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING,&vao);
    glGetIntegerv(GL_ACTIVE_TEXTURE,&active);
    glActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_TEXTURE_BINDING_2D,&tex);
    glGetIntegerv(GL_SAMPLER_BINDING,&sampler);
    glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING,&unpack);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING,&read);
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&draw);
    const GLenum caps[]={GL_SCISSOR_TEST,GL_DEPTH_TEST,GL_STENCIL_TEST,GL_BLEND,GL_CULL_FACE};
    GLboolean enabled[G_N_ELEMENTS(caps)];
    for (size_t i=0;i<G_N_ELEMENTS(caps);i++) {
        enabled[i]=glIsEnabled(caps[i]);
        if (enabled[i]) glDisable(caps[i]);
    }
    glEnable(GL_SCISSOR_TEST);
    glBindFramebuffer(GL_READ_FRAMEBUFFER,draw);
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER,0);
    glBindSampler(0,0);
    glBindTexture(GL_TEXTURE_2D,g->texture);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    glUseProgram(g->program);
    glBindVertexArray(g->vao);
    gboolean bottom=gp_glass_patch(g,area,bar,vp);
    if (bottom) gp_glass_buttons(g,area,bar,vp);
    GtkWidget *panel=g_object_get_data(G_OBJECT(area),"gp-panel");
    if (panel && gp_glass_patch(g,area,panel,vp)) {
        if (!gtk_widget_has_css_class(panel,"gp-refracted")) {
            gtk_widget_add_css_class(panel,"gp-refracted");
            lg_underlay_redraw(area);
        }
        gp_glass_buttons(g,area,panel,vp);
    }
    guint count=0;
    for (guint i=0;lenses && i<lenses->len;i++)
        count+=gp_glass_patch(g,area,g_ptr_array_index(lenses,i),vp);
    glBindVertexArray(vao);
    glUseProgram(current);
    glBindTexture(GL_TEXTURE_2D,tex);
    glBindSampler(0,sampler);
    glActiveTexture(active);
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER,unpack);
    glBindFramebuffer(GL_READ_FRAMEBUFFER,read);
    glScissor(scissor[0],scissor[1],scissor[2],scissor[3]);
    glDisable(GL_SCISSOR_TEST);
    for (size_t i=0;i<G_N_ELEMENTS(caps);i++) if (enabled[i]) glEnable(caps[i]);
    if (bottom) gtk_widget_add_css_class(bar,"gp-refracted");
    if (bottom && !g->traced && g_getenv("GLIMPSE_TRACE")) {
        g_printerr("glass GPU: bottom + %u header lenses\n",count);
        g->traced=TRUE;
    }
}
