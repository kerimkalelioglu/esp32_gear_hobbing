#pragma once

#include "coverage_raster.hpp"

namespace stencil::gfx::detail {

struct RenderPoint {
	double x;
	double y;
};

struct RenderRect {
	double x;
	double y;
	double w;
	double h;
};

struct AffineMatrix {
	double a; double b;
	double c; double d;
	double tx; double ty;
};

struct RenderColor {
	double r;
	double g;
	double b;
	double a;
};

struct GradientStop {
	double offset;
	struct RenderColor color;
};

enum PathCommand {
	RENDERER_PATH_ELEMENT_MOVE_TO		= 0,
	RENDERER_PATH_ELEMENT_LINE_TO		= 1,
	RENDERER_PATH_ELEMENT_CURVE_TO	= 2,
	RENDERER_PATH_ELEMENT_CLOSE		= 3,
};

enum GradientSpread {
	RENDERER_SPREAD_METHOD_PAD		= 0,
	RENDERER_SPREAD_METHOD_REFLECT	= 1,
	RENDERER_SPREAD_METHOD_REPEAT		= 2,
};

enum GradientKind {
	RENDERER_GRADIENT_TYPE_LINEAR		= 0,
	RENDERER_GRADIENT_TYPE_RADIAL		= 1,
};

enum TextureTiling {
	RENDERER_TEXTURE_TYPE_PLAIN		= 0,
	RENDERER_TEXTURE_TYPE_TILED		= 1,
};

enum StrokeCap {
	RENDERER_LINE_CAP_BUTT			= 0,
	RENDERER_LINE_CAP_ROUND			= 1,
	RENDERER_LINE_CAP_SQUARE			= 2,
};

enum StrokeJoin {
	RENDERER_LINE_JOIN_MITER			= 0,
	RENDERER_LINE_JOIN_ROUND			= 1,
	RENDERER_LINE_JOIN_BEVEL			= 2,
};

enum WindingRule {
	RENDERER_FILL_RULE_NON_ZERO		= 0,
	RENDERER_FILL_RULE_EVEN_ODD		= 1,
};

enum PaintKind {
	RENDERER_PAINT_TYPE_COLOR			= 0,
	RENDERER_PAINT_TYPE_GRADIENT		= 1,
	RENDERER_PAINT_TYPE_TEXTURE		= 2,
};

enum BlendOperator {
	RENDERER_OPERATOR_SRC				= 0, /* r = s * ca + d * cia */
	RENDERER_OPERATOR_SRC_OVER		= 1, /* r = (s + d * sia) * ca + d * cia */
	RENDERER_OPERATOR_DST_IN			= 2, /* r = d * sa * ca + d * cia */
	RENDERER_OPERATOR_DST_OUT			= 3, /* r = d * sia * ca + d * cia */
};

struct SurfaceStorage {
	int ref;
	int width;
	int height;
	int stride;
	int owndata;
	void * pixels;
};

struct RenderPath {
	int contours;
	struct RenderPoint start;
	struct {
		enum PathCommand * data;
		int size;
		int capacity;
	} elements;
	struct {
		struct RenderPoint * data;
		int size;
		int capacity;
	} points;
};

struct GradientPaint {
	enum GradientKind type;
	enum GradientSpread spread;
	struct AffineMatrix matrix;
	double values[6];
	double opacity;
	struct {
		struct GradientStop * data;
		int size;
		int capacity;
	} stops;
};

struct TexturePaint {
	enum TextureTiling type;
	struct SurfaceStorage * surface;
	struct AffineMatrix matrix;
	double opacity;
};

struct RenderPaint {
	enum PaintKind type;
	struct RenderColor color;
	struct GradientPaint gradient;
	struct TexturePaint texture;
};

struct CoverageRun {
	int x;
	int len;
	int y;
	unsigned char coverage;
};

struct CoverageRuns {
	struct {
		struct CoverageRun * data;
		int size;
		int capacity;
	} spans;
	int x;
	int y;
	int w;
	int h;
};

struct DashPattern {
	double offset;
	double * data;
	int size;
};

struct StrokeStyle {
	double width;
	double miterlimit;
	enum StrokeCap cap;
	enum StrokeJoin join;
	struct DashPattern * dash;
};

struct RendererState {
	struct CoverageRuns * clippath;
	struct RenderPaint paint;
	struct AffineMatrix matrix;
	enum WindingRule winding;
	struct StrokeStyle stroke;
	enum BlendOperator op;
	double opacity;
	struct RendererState * next;
};

struct RendererCore {
	struct SurfaceStorage * surface;
	struct RendererState * state;
	struct RenderPath * path;
	struct CoverageRuns * rle;
	struct CoverageRuns * clippath;
	struct RenderRect clip;
	void * outline_data;
	size_t outline_size;
};

template <typename T>
constexpr T minimumOf(T lhs, T rhs) noexcept {
	return lhs < rhs ? lhs : rhs;
}

template <typename T>
constexpr T maximumOf(T lhs, T rhs) noexcept {
	return lhs > rhs ? lhs : rhs;
}

template <typename T>
constexpr T clampValue(T value, T lower, T upper) noexcept {
	return minimumOf(maximumOf(lower, value), upper);
}

constexpr uint32_t alphaOf(uint32_t color) noexcept {
	return color >> 24;
}

constexpr uint32_t divideBy255(uint32_t value) noexcept {
	return (value + (value >> 8) + 0x80u) >> 8;
}

constexpr uint32_t byteMultiply(uint32_t color, uint32_t alpha) noexcept {
	return (((((color >> 8) & 0x00ff00ffu) * alpha) & 0xff00ff00u) +
			(((((color & 0x00ff00ffu) * alpha) >> 8) & 0x00ff00ffu)));
}

void renderer_memfill32(uint32_t * dst, uint32_t val, int len);
void renderer_comp_solid_source(uint32_t * dst, int len, uint32_t color, uint32_t alpha);
void renderer_comp_solid_source_over(uint32_t * dst, int len, uint32_t color, uint32_t alpha);
void renderer_comp_solid_destination_in(uint32_t * dst, int len, uint32_t color, uint32_t alpha);
void renderer_comp_solid_destination_out(uint32_t * dst, int len, uint32_t color, uint32_t alpha);
void renderer_comp_source(uint32_t * dst, int len, uint32_t * src, uint32_t alpha);
void renderer_comp_source_over(uint32_t * dst, int len, uint32_t * src, uint32_t alpha);
void renderer_comp_destination_in(uint32_t * dst, int len, uint32_t * src, uint32_t alpha);
void renderer_comp_destination_out(uint32_t * dst, int len, uint32_t * src, uint32_t alpha);

void renderer_matrix_init(struct AffineMatrix * m, double a, double b, double c, double d, double tx, double ty);
void renderer_matrix_init_identity(struct AffineMatrix * m);
void renderer_matrix_init_translate(struct AffineMatrix * m, double tx, double ty);
void renderer_matrix_init_scale(struct AffineMatrix * m, double sx, double sy);
void renderer_matrix_init_rotate(struct AffineMatrix * m, double r);
void renderer_matrix_translate(struct AffineMatrix * m, double tx, double ty);
void renderer_matrix_scale(struct AffineMatrix * m, double sx, double sy);
void renderer_matrix_rotate(struct AffineMatrix * m, double r);
void renderer_matrix_multiply(struct AffineMatrix * m, struct AffineMatrix * m1, struct AffineMatrix * m2);
void renderer_matrix_invert(struct AffineMatrix * m);
void renderer_matrix_map_point(struct AffineMatrix * m, struct RenderPoint * p1, struct RenderPoint * p2);

struct SurfaceStorage * renderer_surface_create(int width, int height);
struct SurfaceStorage * renderer_surface_create_for_data(int width, int height, void * pixels);
void renderer_surface_destroy(struct SurfaceStorage * surface);
struct SurfaceStorage * renderer_surface_reference(struct SurfaceStorage * surface);

void renderer_gradient_set_values_linear(struct GradientPaint * gradient, double x1, double y1, double x2, double y2);
void renderer_gradient_set_values_radial(struct GradientPaint * gradient, double cx, double cy, double cr, double fx, double fy, double fr);
void renderer_gradient_set_spread(struct GradientPaint * gradient, enum GradientSpread spread);
void renderer_gradient_set_matrix(struct GradientPaint * gradient, struct AffineMatrix * m);
void renderer_gradient_set_opacity(struct GradientPaint * gradient, double opacity);
void renderer_gradient_add_stop_rgb(struct GradientPaint * gradient, double offset, double r, double g, double b);
void renderer_gradient_add_stop_rgba(struct GradientPaint * gradient, double offset, double r, double g, double b, double a);
void renderer_gradient_add_stop_color(struct GradientPaint * gradient, double offset, struct RenderColor * color);
void renderer_gradient_add_stop(struct GradientPaint * gradient, struct GradientStop * stop);
void renderer_gradient_clear_stops(struct GradientPaint * gradient);

void renderer_texture_set_type(struct TexturePaint * texture, enum TextureTiling type);
void renderer_texture_set_matrix(struct TexturePaint * texture, struct AffineMatrix * m);
void renderer_texture_set_surface(struct TexturePaint * texture, struct SurfaceStorage * surface);
void renderer_texture_set_opacity(struct TexturePaint * texture, double opacity);

struct RendererCore * renderer_create(struct SurfaceStorage * surface);
void renderer_destroy(struct RendererCore * ctx);
void renderer_save(struct RendererCore * ctx);
void renderer_restore(struct RendererCore * ctx);
struct RenderColor * renderer_set_source_rgb(struct RendererCore * ctx, double r, double g, double b);
struct RenderColor * renderer_set_source_rgba(struct RendererCore * ctx, double r, double g, double b, double a);
struct RenderColor * renderer_set_source_color(struct RendererCore * ctx, struct RenderColor * color);
struct GradientPaint * renderer_set_source_linear_gradient(struct RendererCore * ctx, double x1, double y1, double x2, double y2);
struct GradientPaint * renderer_set_source_radial_gradient(struct RendererCore * ctx, double cx, double cy, double cr, double fx, double fy, double fr);
struct TexturePaint * renderer_set_source_surface(struct RendererCore * ctx, struct SurfaceStorage * surface, double x, double y);
void renderer_set_operator(struct RendererCore * ctx, enum BlendOperator op);
void renderer_set_opacity(struct RendererCore * ctx, double opacity);
void renderer_set_fill_rule(struct RendererCore * ctx, enum WindingRule winding);
void renderer_set_line_width(struct RendererCore * ctx, double width);
void renderer_set_line_cap(struct RendererCore * ctx, enum StrokeCap cap);
void renderer_set_line_join(struct RendererCore * ctx, enum StrokeJoin join);
void renderer_set_miter_limit(struct RendererCore * ctx, double limit);
void renderer_set_dash(struct RendererCore * ctx, double * dashes, int ndash, double offset);
void renderer_translate(struct RendererCore * ctx, double tx, double ty);
void renderer_scale(struct RendererCore * ctx, double sx, double sy);
void renderer_rotate(struct RendererCore * ctx, double r);
void renderer_transform(struct RendererCore * ctx, struct AffineMatrix * m);
void renderer_set_matrix(struct RendererCore * ctx, struct AffineMatrix * m);
void renderer_identity_matrix(struct RendererCore * ctx);
void renderer_move_to(struct RendererCore * ctx, double x, double y);
void renderer_line_to(struct RendererCore * ctx, double x, double y);
void renderer_curve_to(struct RendererCore * ctx, double x1, double y1, double x2, double y2, double x3, double y3);
void renderer_quad_to(struct RendererCore * ctx, double x1, double y1, double x2, double y2);
void renderer_rel_move_to(struct RendererCore * ctx, double dx, double dy);
void renderer_rel_line_to(struct RendererCore * ctx, double dx, double dy);
void renderer_rel_curve_to(struct RendererCore * ctx, double dx1, double dy1, double dx2, double dy2, double dx3, double dy3);
void renderer_rel_quad_to(struct RendererCore * ctx, double dx1, double dy1, double dx2, double dy2);
void renderer_rectangle(struct RendererCore * ctx, double x, double y, double w, double h);
void renderer_round_rectangle(struct RendererCore * ctx, double x, double y, double w, double h, double rx, double ry);
void renderer_ellipse(struct RendererCore * ctx, double cx, double cy, double rx, double ry);
void renderer_circle(struct RendererCore * ctx, double cx, double cy, double r);
void renderer_arc(struct RendererCore * ctx, double cx, double cy, double r, double a0, double a1);
void renderer_arc_negative(struct RendererCore * ctx, double cx, double cy, double r, double a0, double a1);
void renderer_new_path(struct RendererCore * ctx);
void renderer_close_path(struct RendererCore * ctx);
void renderer_reset_clip(struct RendererCore * ctx);
void renderer_clip(struct RendererCore * ctx);
void renderer_clip_preserve(struct RendererCore * ctx);
void renderer_fill(struct RendererCore * ctx);
void renderer_fill_preserve(struct RendererCore * ctx);
void renderer_stroke(struct RendererCore * ctx);
void renderer_stroke_preserve(struct RendererCore * ctx);
void renderer_paint(struct RendererCore * ctx);

}  // namespace stencil::gfx::detail
