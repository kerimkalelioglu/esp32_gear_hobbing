#include "vector_graphics.hpp"

#include <algorithm>

#include "detail/vector_renderer_core.hpp"

namespace stencil::gfx {
namespace {

detail::AffineMatrix native(const Transform& transform) noexcept {
  return {transform.scaleX, transform.shearY, transform.shearX,
          transform.scaleY, transform.translateX, transform.translateY};
}

detail::RendererCore* context(detail::RendererCore* handle) noexcept { return handle; }
detail::SurfaceStorage* surface(detail::SurfaceStorage* handle) noexcept { return handle; }
detail::GradientPaint* gradient(detail::GradientPaint* handle) noexcept { return handle; }
detail::TexturePaint* texture(detail::TexturePaint* handle) noexcept { return handle; }

}  // namespace

Transform Transform::identity() noexcept { return {}; }

Transform Transform::translation(double x, double y) noexcept {
  return {1.0, 0.0, 0.0, 1.0, x, y};
}

Transform Transform::scaling(double x, double y) noexcept {
  return {x, 0.0, 0.0, y, 0.0, 0.0};
}

Transform Transform::rotation(double radians) noexcept {
  detail::AffineMatrix matrix;
  detail::renderer_matrix_init_rotate(&matrix, radians);
  return {matrix.a, matrix.b, matrix.c, matrix.d, matrix.tx, matrix.ty};
}

Transform Transform::inverted() const noexcept {
  detail::AffineMatrix matrix = native(*this);
  detail::renderer_matrix_invert(&matrix);
  return {matrix.a, matrix.b, matrix.c, matrix.d, matrix.tx, matrix.ty};
}

VectorPoint Transform::map(VectorPoint point) const noexcept {
  detail::AffineMatrix matrix = native(*this);
  detail::RenderPoint source{point.x, point.y};
  detail::RenderPoint destination{};
  detail::renderer_matrix_map_point(&matrix, &source, &destination);
  return {destination.x, destination.y};
}

Transform Transform::multiplied(const Transform& rhs) const noexcept {
  detail::AffineMatrix lhsMatrix = native(*this);
  detail::AffineMatrix rhsMatrix = native(rhs);
  detail::AffineMatrix result;
  detail::renderer_matrix_multiply(&result, &lhsMatrix, &rhsMatrix);
  return {result.a, result.b, result.c, result.d, result.tx, result.ty};
}

Surface::Surface(int width, int height) noexcept
    : handle_(width > 0 && height > 0 ? detail::renderer_surface_create(width, height) : nullptr) {}

Surface Surface::wrap(int width, int height, std::uint32_t* argbPixels,
                      int originX, int originY) noexcept {
  if (width <= 0 || height <= 0 || !argbPixels) return {};
  return Surface(detail::renderer_surface_create_for_data(width, height, argbPixels),
                 originX, originY);
}

Surface::~Surface() {
  if (handle_) detail::renderer_surface_destroy(surface(handle_));
}

Surface::Surface(Surface&& other) noexcept
    : handle_(other.handle_), originX_(other.originX_), originY_(other.originY_) {
  other.handle_ = nullptr;
  other.originX_ = 0;
  other.originY_ = 0;
}

Surface& Surface::operator=(Surface&& other) noexcept {
  if (this == &other) return *this;
  if (handle_) detail::renderer_surface_destroy(surface(handle_));
  handle_ = other.handle_;
  originX_ = other.originX_;
  originY_ = other.originY_;
  other.handle_ = nullptr;
  other.originX_ = 0;
  other.originY_ = 0;
  return *this;
}

int Surface::width() const noexcept { return handle_ ? surface(handle_)->width : 0; }
int Surface::height() const noexcept { return handle_ ? surface(handle_)->height : 0; }
int Surface::strideBytes() const noexcept { return handle_ ? surface(handle_)->stride : 0; }

std::uint32_t* Surface::pixels() noexcept {
  return handle_ ? static_cast<std::uint32_t*>(surface(handle_)->pixels) : nullptr;
}

const std::uint32_t* Surface::pixels() const noexcept {
  return handle_ ? static_cast<const std::uint32_t*>(surface(handle_)->pixels) : nullptr;
}

void Gradient::setSpread(SpreadMethod method) noexcept {
  if (handle_) detail::renderer_gradient_set_spread(gradient(handle_), static_cast<detail::GradientSpread>(method));
}

void Gradient::setTransform(const Transform& transformValue) noexcept {
  if (!handle_) return;
  detail::AffineMatrix matrix = native(transformValue);
  detail::renderer_gradient_set_matrix(gradient(handle_), &matrix);
}

void Gradient::setOpacity(double opacity) noexcept {
  if (handle_) detail::renderer_gradient_set_opacity(gradient(handle_), std::clamp(opacity, 0.0, 1.0));
}

void Gradient::addStop(double offset, Rgba color) noexcept {
  if (!handle_) return;
  detail::renderer_gradient_add_stop_rgba(gradient(handle_), std::clamp(offset, 0.0, 1.0),
                            color.red, color.green, color.blue, color.alpha);
}

void Gradient::clearStops() noexcept {
  if (handle_) detail::renderer_gradient_clear_stops(gradient(handle_));
}

void Texture::setMode(TextureMode mode) noexcept {
  if (handle_) detail::renderer_texture_set_type(texture(handle_), static_cast<detail::TextureTiling>(mode));
}

void Texture::setTransform(const Transform& transformValue) noexcept {
  if (!handle_) return;
  detail::AffineMatrix matrix = native(transformValue);
  detail::renderer_texture_set_matrix(texture(handle_), &matrix);
}

void Texture::setOpacity(double opacity) noexcept {
  if (handle_) detail::renderer_texture_set_opacity(texture(handle_), std::clamp(opacity, 0.0, 1.0));
}

DrawingContext::DrawingContext(Surface& target) noexcept
    : handle_(target.valid() ? detail::renderer_create(surface(target.handle_)) : nullptr) {
  if (handle_ && (target.originX_ != 0 || target.originY_ != 0)) {
    detail::renderer_translate(handle_, -target.originX_, -target.originY_);
  }
}

DrawingContext::~DrawingContext() {
  if (handle_) detail::renderer_destroy(context(handle_));
}

DrawingContext::DrawingContext(DrawingContext&& other) noexcept : handle_(other.handle_) {
  other.handle_ = nullptr;
}

DrawingContext& DrawingContext::operator=(DrawingContext&& other) noexcept {
  if (this == &other) return *this;
  if (handle_) detail::renderer_destroy(context(handle_));
  handle_ = other.handle_;
  other.handle_ = nullptr;
  return *this;
}

void DrawingContext::save() noexcept { if (handle_) detail::renderer_save(context(handle_)); }
void DrawingContext::restore() noexcept { if (handle_) detail::renderer_restore(context(handle_)); }

void DrawingContext::setSource(Rgba color) noexcept {
  if (handle_) detail::renderer_set_source_rgba(context(handle_), color.red, color.green, color.blue,
                                  color.alpha);
}

Gradient DrawingContext::setLinearGradient(double x0, double y0, double x1,
                                           double y1) noexcept {
  return Gradient(handle_ ? detail::renderer_set_source_linear_gradient(context(handle_), x0, y0, x1, y1)
                          : nullptr);
}

Gradient DrawingContext::setRadialGradient(double centerX, double centerY,
                                           double centerRadius, double focusX,
                                           double focusY, double focusRadius) noexcept {
  return Gradient(handle_ ? detail::renderer_set_source_radial_gradient(context(handle_), centerX,
                                                           centerY, centerRadius, focusX,
                                                           focusY, focusRadius)
                          : nullptr);
}

Texture DrawingContext::setTexture(Surface& source, double x, double y) noexcept {
  return Texture(handle_ && source.valid()
                     ? detail::renderer_set_source_surface(context(handle_), surface(source.handle_), x, y)
                     : nullptr);
}

void DrawingContext::setCompositeOperator(CompositeOperator operation) noexcept {
  if (handle_) detail::renderer_set_operator(context(handle_), static_cast<detail::BlendOperator>(operation));
}

void DrawingContext::setOpacity(double opacity) noexcept {
  if (handle_) detail::renderer_set_opacity(context(handle_), std::clamp(opacity, 0.0, 1.0));
}

void DrawingContext::setFillRule(FillRule rule) noexcept {
  if (handle_) detail::renderer_set_fill_rule(context(handle_), static_cast<detail::WindingRule>(rule));
}

void DrawingContext::setLineWidth(double width) noexcept {
  if (handle_) detail::renderer_set_line_width(context(handle_), width);
}

void DrawingContext::setLineCap(LineCap cap) noexcept {
  if (handle_) detail::renderer_set_line_cap(context(handle_), static_cast<detail::StrokeCap>(cap));
}

void DrawingContext::setLineJoin(LineJoin join) noexcept {
  if (handle_) detail::renderer_set_line_join(context(handle_), static_cast<detail::StrokeJoin>(join));
}

void DrawingContext::setMiterLimit(double limit) noexcept {
  if (handle_) detail::renderer_set_miter_limit(context(handle_), limit);
}

void DrawingContext::setDash(const double* lengths, int count, double offset) noexcept {
  if (handle_) detail::renderer_set_dash(context(handle_), const_cast<double*>(lengths), count, offset);
}

void DrawingContext::translate(double x, double y) noexcept {
  if (handle_) detail::renderer_translate(context(handle_), x, y);
}

void DrawingContext::scale(double x, double y) noexcept {
  if (handle_) detail::renderer_scale(context(handle_), x, y);
}

void DrawingContext::rotate(double radians) noexcept {
  if (handle_) detail::renderer_rotate(context(handle_), radians);
}

void DrawingContext::transform(const Transform& value) noexcept {
  if (!handle_) return;
  detail::AffineMatrix matrix = native(value);
  detail::renderer_transform(context(handle_), &matrix);
}

void DrawingContext::setTransform(const Transform& value) noexcept {
  if (!handle_) return;
  detail::AffineMatrix matrix = native(value);
  detail::renderer_set_matrix(context(handle_), &matrix);
}

void DrawingContext::resetTransform() noexcept {
  if (handle_) detail::renderer_identity_matrix(context(handle_));
}

void DrawingContext::moveTo(double x, double y) noexcept { if (handle_) detail::renderer_move_to(context(handle_), x, y); }
void DrawingContext::lineTo(double x, double y) noexcept { if (handle_) detail::renderer_line_to(context(handle_), x, y); }
void DrawingContext::cubicTo(double c1x, double c1y, double c2x, double c2y,
                             double x, double y) noexcept {
  if (handle_) detail::renderer_curve_to(context(handle_), c1x, c1y, c2x, c2y, x, y);
}
void DrawingContext::quadraticTo(double cx, double cy, double x, double y) noexcept {
  if (handle_) detail::renderer_quad_to(context(handle_), cx, cy, x, y);
}
void DrawingContext::relativeMoveTo(double x, double y) noexcept { if (handle_) detail::renderer_rel_move_to(context(handle_), x, y); }
void DrawingContext::relativeLineTo(double x, double y) noexcept { if (handle_) detail::renderer_rel_line_to(context(handle_), x, y); }
void DrawingContext::relativeCubicTo(double c1x, double c1y, double c2x,
                                     double c2y, double x, double y) noexcept {
  if (handle_) detail::renderer_rel_curve_to(context(handle_), c1x, c1y, c2x, c2y, x, y);
}
void DrawingContext::relativeQuadraticTo(double cx, double cy, double x,
                                         double y) noexcept {
  if (handle_) detail::renderer_rel_quad_to(context(handle_), cx, cy, x, y);
}

void DrawingContext::rectangle(VectorRect rect) noexcept {
  if (handle_) detail::renderer_rectangle(context(handle_), rect.x, rect.y, rect.width, rect.height);
}
void DrawingContext::roundedRectangle(VectorRect rect, double rx, double ry) noexcept {
  if (handle_) detail::renderer_round_rectangle(context(handle_), rect.x, rect.y, rect.width, rect.height,
                                  rx, ry);
}
void DrawingContext::ellipse(VectorPoint center, double rx, double ry) noexcept {
  if (handle_) detail::renderer_ellipse(context(handle_), center.x, center.y, rx, ry);
}
void DrawingContext::circle(VectorPoint center, double radius) noexcept {
  if (handle_) detail::renderer_circle(context(handle_), center.x, center.y, radius);
}
void DrawingContext::arc(VectorPoint center, double radius, double start,
                         double end) noexcept {
  if (handle_) detail::renderer_arc(context(handle_), center.x, center.y, radius, start, end);
}
void DrawingContext::arcNegative(VectorPoint center, double radius, double start,
                                 double end) noexcept {
  if (handle_) detail::renderer_arc_negative(context(handle_), center.x, center.y, radius, start, end);
}
void DrawingContext::closePath() noexcept { if (handle_) detail::renderer_close_path(context(handle_)); }
void DrawingContext::clearPath() noexcept { if (handle_) detail::renderer_new_path(context(handle_)); }
void DrawingContext::resetClip() noexcept { if (handle_) detail::renderer_reset_clip(context(handle_)); }
void DrawingContext::clip(bool preservePath) noexcept {
  if (!handle_) return;
  preservePath ? detail::renderer_clip_preserve(context(handle_)) : detail::renderer_clip(context(handle_));
}
void DrawingContext::fill(bool preservePath) noexcept {
  if (!handle_) return;
  preservePath ? detail::renderer_fill_preserve(context(handle_)) : detail::renderer_fill(context(handle_));
}
void DrawingContext::stroke(bool preservePath) noexcept {
  if (!handle_) return;
  preservePath ? detail::renderer_stroke_preserve(context(handle_)) : detail::renderer_stroke(context(handle_));
}
void DrawingContext::paint() noexcept { if (handle_) detail::renderer_paint(context(handle_)); }

}  // namespace stencil::gfx
