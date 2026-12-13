#pragma once

#include <cstdint>

namespace stencil::gfx {

namespace detail {
struct SurfaceStorage;
struct GradientPaint;
struct TexturePaint;
struct RendererCore;
}  // namespace detail

struct VectorPoint {
  double x{0.0};
  double y{0.0};
};

struct VectorRect {
  double x{0.0};
  double y{0.0};
  double width{0.0};
  double height{0.0};
};

struct Transform {
  double scaleX{1.0};
  double shearY{0.0};
  double shearX{0.0};
  double scaleY{1.0};
  double translateX{0.0};
  double translateY{0.0};

  [[nodiscard]] static Transform identity() noexcept;
  [[nodiscard]] static Transform translation(double x, double y) noexcept;
  [[nodiscard]] static Transform scaling(double x, double y) noexcept;
  [[nodiscard]] static Transform rotation(double radians) noexcept;
  [[nodiscard]] Transform inverted() const noexcept;
  [[nodiscard]] VectorPoint map(VectorPoint point) const noexcept;
  [[nodiscard]] Transform multiplied(const Transform& rhs) const noexcept;
};

struct Rgba {
  double red{0.0};
  double green{0.0};
  double blue{0.0};
  double alpha{1.0};

  [[nodiscard]] static constexpr Rgba fromBytes(std::uint8_t red,
                                                std::uint8_t green,
                                                std::uint8_t blue,
                                                std::uint8_t alpha = 255) noexcept {
    return {red / 255.0, green / 255.0, blue / 255.0, alpha / 255.0};
  }
};

enum class SpreadMethod : std::uint8_t { Pad, Reflect, Repeat };
enum class TextureMode : std::uint8_t { Plain, Tiled };
enum class LineCap : std::uint8_t { Butt, Round, Square };
enum class LineJoin : std::uint8_t { Miter, Round, Bevel };
enum class FillRule : std::uint8_t { NonZero, EvenOdd };
enum class CompositeOperator : std::uint8_t {
  Source,
  SourceOver,
  DestinationIn,
  DestinationOut,
};

class Surface final {
 public:
  Surface() noexcept = default;
  Surface(int width, int height) noexcept;
  static Surface wrap(int width, int height, std::uint32_t* argbPixels,
                      int originX = 0, int originY = 0) noexcept;
  ~Surface();

  Surface(const Surface&) = delete;
  Surface& operator=(const Surface&) = delete;
  Surface(Surface&& other) noexcept;
  Surface& operator=(Surface&& other) noexcept;

  [[nodiscard]] bool valid() const noexcept { return handle_ != nullptr; }
  [[nodiscard]] int width() const noexcept;
  [[nodiscard]] int height() const noexcept;
  [[nodiscard]] int strideBytes() const noexcept;
  [[nodiscard]] int originX() const noexcept { return originX_; }
  [[nodiscard]] int originY() const noexcept { return originY_; }
  [[nodiscard]] std::uint32_t* pixels() noexcept;
  [[nodiscard]] const std::uint32_t* pixels() const noexcept;

 private:
  explicit Surface(detail::SurfaceStorage* storage, int originX = 0,
                   int originY = 0) noexcept
      : handle_(storage), originX_(originX), originY_(originY) {}
  detail::SurfaceStorage* handle_{nullptr};
  int originX_{0};
  int originY_{0};
  friend class DrawingContext;
};

class Gradient final {
 public:
  Gradient() noexcept = default;
  void setSpread(SpreadMethod method) noexcept;
  void setTransform(const Transform& transform) noexcept;
  void setOpacity(double opacity) noexcept;
  void addStop(double offset, Rgba color) noexcept;
  void clearStops() noexcept;
  [[nodiscard]] bool valid() const noexcept { return handle_ != nullptr; }

 private:
  explicit Gradient(detail::GradientPaint* paint) noexcept : handle_(paint) {}
  detail::GradientPaint* handle_{nullptr};
  friend class DrawingContext;
};

class Texture final {
 public:
  Texture() noexcept = default;
  void setMode(TextureMode mode) noexcept;
  void setTransform(const Transform& transform) noexcept;
  void setOpacity(double opacity) noexcept;
  [[nodiscard]] bool valid() const noexcept { return handle_ != nullptr; }

 private:
  explicit Texture(detail::TexturePaint* paint) noexcept : handle_(paint) {}
  detail::TexturePaint* handle_{nullptr};
  friend class DrawingContext;
};

class DrawingContext final {
 public:
  explicit DrawingContext(Surface& surface) noexcept;
  ~DrawingContext();

  DrawingContext(const DrawingContext&) = delete;
  DrawingContext& operator=(const DrawingContext&) = delete;
  DrawingContext(DrawingContext&& other) noexcept;
  DrawingContext& operator=(DrawingContext&& other) noexcept;

  [[nodiscard]] bool valid() const noexcept { return handle_ != nullptr; }

  void save() noexcept;
  void restore() noexcept;
  void setSource(Rgba color) noexcept;
  [[nodiscard]] Gradient setLinearGradient(double x0, double y0,
                                           double x1, double y1) noexcept;
  [[nodiscard]] Gradient setRadialGradient(double centerX, double centerY,
                                           double centerRadius, double focusX,
                                           double focusY, double focusRadius) noexcept;
  [[nodiscard]] Texture setTexture(Surface& surface, double x, double y) noexcept;
  void setCompositeOperator(CompositeOperator operation) noexcept;
  void setOpacity(double opacity) noexcept;
  void setFillRule(FillRule rule) noexcept;
  void setLineWidth(double width) noexcept;
  void setLineCap(LineCap cap) noexcept;
  void setLineJoin(LineJoin join) noexcept;
  void setMiterLimit(double limit) noexcept;
  void setDash(const double* lengths, int count, double offset = 0.0) noexcept;

  void translate(double x, double y) noexcept;
  void scale(double x, double y) noexcept;
  void rotate(double radians) noexcept;
  void transform(const Transform& transform) noexcept;
  void setTransform(const Transform& transform) noexcept;
  void resetTransform() noexcept;

  void moveTo(double x, double y) noexcept;
  void lineTo(double x, double y) noexcept;
  void cubicTo(double control1X, double control1Y, double control2X,
               double control2Y, double x, double y) noexcept;
  void quadraticTo(double controlX, double controlY, double x, double y) noexcept;
  void relativeMoveTo(double x, double y) noexcept;
  void relativeLineTo(double x, double y) noexcept;
  void relativeCubicTo(double control1X, double control1Y, double control2X,
                       double control2Y, double x, double y) noexcept;
  void relativeQuadraticTo(double controlX, double controlY,
                           double x, double y) noexcept;
  void rectangle(VectorRect rect) noexcept;
  void roundedRectangle(VectorRect rect, double radiusX,
                        double radiusY) noexcept;
  void ellipse(VectorPoint center, double radiusX, double radiusY) noexcept;
  void circle(VectorPoint center, double radius) noexcept;
  void arc(VectorPoint center, double radius, double startRadians,
           double endRadians) noexcept;
  void arcNegative(VectorPoint center, double radius, double startRadians,
                   double endRadians) noexcept;
  void closePath() noexcept;
  void clearPath() noexcept;

  void resetClip() noexcept;
  void clip(bool preservePath = false) noexcept;
  void fill(bool preservePath = false) noexcept;
  void stroke(bool preservePath = false) noexcept;
  void paint() noexcept;

 private:
  detail::RendererCore* handle_{nullptr};
};

}  // namespace stencil::gfx
