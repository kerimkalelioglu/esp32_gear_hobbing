/*
 * Modern C++ integration of the original reference renderer.
 *
 * Copyright(c) 2007-2023 Jianjun Jiang <8192542@qq.com>
 * Mobile phone: +86-18665388956
 * QQ: 8192542
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 *
 */

#include "vector_renderer_core.hpp"
#include "memory.hpp"

// The reference renderer marks its blitters weak so a platform can supply an
// optimised replacement (e.g. SIMD) by simply linking a strong definition.
// GCC can only *emulate* weak definitions on PE/COFF: it emits them as
// ".weak.<symbol>.<default>" externals, and taking their address for the
// compositor dispatch tables then yields the wrong function. The mismatched
// callee writes past the destination span and corrupts the heap. ELF (Xtensa
// ESP32, Linux) and Mach-O resolve weak definitions natively, so keep the
// override hook exactly where the object format supports it and drop it on
// Windows, where nothing overrides these blitters anyway.
#if defined(__ELF__) || defined(__APPLE__)
#define RENDERER_OVERRIDABLE __attribute__((weak))
#else
#define RENDERER_OVERRIDABLE
#endif

namespace stencil::gfx::detail {

#define renderer_array_init(array) \
	do { \
		array.data = NULL; \
		array.size = 0; \
		array.capacity = 0; \
	} while(0)

template <typename Array>
static bool renderer_array_ensure(Array& array, int count)
{
	if(count <= 0)
		return true;
	if(array.size > INT_MAX - count)
		return false;
	const int required = array.size + count;
	if(required <= array.capacity)
		return true;
	int newcapacity = array.capacity == 0 ? 8 : array.capacity;
	while(newcapacity < required)
	{
		if(newcapacity > INT_MAX / 2)
		{
			newcapacity = required;
			break;
		}
		newcapacity <<= 1;
	}
	auto * resized = static_cast<decltype(array.data)>(
		rendererReallocate(array.data, (size_t)newcapacity * sizeof(array.data[0])));
	if(!resized)
		return false;
	array.data = resized;
	array.capacity = newcapacity;
	return true;
}

static inline void renderer_color_init_rgba(struct RenderColor * color, double r, double g, double b, double a)
{
	color->r = r;
	color->g = g;
	color->b = b;
	color->a = a;
}

void renderer_matrix_init(struct AffineMatrix * m, double a, double b, double c, double d, double tx, double ty)
{
	m->a = a;   m->b = b;
	m->c = c;   m->d = d;
	m->tx = tx; m->ty = ty;
}

void renderer_matrix_init_identity(struct AffineMatrix * m)
{
	m->a = 1;  m->b = 0;
	m->c = 0;  m->d = 1;
	m->tx = 0; m->ty = 0;
}

void renderer_matrix_init_translate(struct AffineMatrix * m, double tx, double ty)
{
	m->a = 1;   m->b = 0;
	m->c = 0;   m->d = 1;
	m->tx = tx; m->ty = ty;
}

void renderer_matrix_init_scale(struct AffineMatrix * m, double sx, double sy)
{
	m->a = sx; m->b = 0;
	m->c = 0;  m->d = sy;
	m->tx = 0; m->ty = 0;
}

void renderer_matrix_init_rotate(struct AffineMatrix * m, double r)
{
	double s = sin(r);
	double c = cos(r);

	m->a = c;   m->b = s;
	m->c = -s;  m->d = c;
	m->tx = 0;  m->ty = 0;
}

void renderer_matrix_translate(struct AffineMatrix * m, double tx, double ty)
{
	m->tx += m->a * tx + m->c * ty;
	m->ty += m->b * tx + m->d * ty;
}

void renderer_matrix_scale(struct AffineMatrix * m, double sx, double sy)
{
	m->a *= sx;
	m->b *= sx;
	m->c *= sy;
	m->d *= sy;
}

void renderer_matrix_rotate(struct AffineMatrix * m, double r)
{
	double s = sin(r);
	double c = cos(r);
	double ca = c * m->a;
	double cb = c * m->b;
	double cc = c * m->c;
	double cd = c * m->d;
	double sa = s * m->a;
	double sb = s * m->b;
	double sc = s * m->c;
	double sd = s * m->d;

	m->a = ca + sc;
	m->b = cb + sd;
	m->c = cc - sa;
	m->d = cd - sb;
}

void renderer_matrix_multiply(struct AffineMatrix * m, struct AffineMatrix * m1, struct AffineMatrix * m2)
{
	struct AffineMatrix t;

	t.a = m1->a * m2->a;
	t.b = 0.0;
	t.c = 0.0;
	t.d = m1->d * m2->d;
	t.tx = m1->tx * m2->a + m2->tx;
	t.ty = m1->ty * m2->d + m2->ty;
	if(m1->b != 0.0 || m1->c != 0.0 || m2->b != 0.0 || m2->c != 0.0)
	{
		t.a += m1->b * m2->c;
		t.b += m1->a * m2->b + m1->b * m2->d;
		t.c += m1->c * m2->a + m1->d * m2->c;
		t.d += m1->c * m2->b;
		t.tx += m1->ty * m2->c;
		t.ty += m1->tx * m2->b;
	}
	memcpy(m, &t, sizeof(struct AffineMatrix));
}

void renderer_matrix_invert(struct AffineMatrix * m)
{
	double a, b, c, d, tx, ty;
	double det;

	if((m->c == 0.0) && (m->b == 0.0))
	{
		m->tx = -m->tx;
		m->ty = -m->ty;
		if(m->a != 1.0)
		{
			if(m->a == 0.0)
				return;
			m->a = 1.0 / m->a;
			m->tx *= m->a;
		}
		if(m->d != 1.0)
		{
			if(m->d == 0.0)
				return;
			m->d = 1.0 / m->d;
			m->ty *= m->d;
		}
	}
	else
	{
		det = m->a * m->d - m->b * m->c;
		if(det != 0.0)
		{
			a  = m->a;
			b  = m->b;
			c  = m->c;
			d  = m->d;
			tx = m->tx;
			ty = m->ty;
			m->a = d / det;
			m->b = -b / det;
			m->c = -c / det;
			m->d = a / det;
			m->tx = (c * ty - d * tx) / det;
			m->ty = (b * tx - a * ty) / det;
		}
	}
}

void renderer_matrix_map_point(struct AffineMatrix * m, struct RenderPoint * p1, struct RenderPoint * p2)
{
	p2->x = p1->x * m->a + p1->y * m->c + m->tx;
	p2->y = p1->x * m->b + p1->y * m->d + m->ty;
}

struct SurfaceStorage * renderer_surface_create(int width, int height)
{
	if(width <= 0 || height <= 0 || width > INT_MAX / 4 ||
		(size_t)height > SIZE_MAX / ((size_t)width * 4u))
		return NULL;
	struct SurfaceStorage * surface = static_cast<struct SurfaceStorage *>(rendererAllocate(sizeof(struct SurfaceStorage)));
	if(!surface)
		return NULL;
	surface->ref = 1;
	surface->width = width;
	surface->height = height;
	surface->stride = width << 2;
	surface->owndata = 1;
	surface->pixels = rendererCallocate(1, (size_t)(height * surface->stride));
	if(!surface->pixels)
	{
		rendererDeallocate(surface);
		return NULL;
	}
	return surface;
}

struct SurfaceStorage * renderer_surface_create_for_data(int width, int height, void * pixels)
{
	if(width <= 0 || height <= 0 || width > INT_MAX / 4 || !pixels)
		return NULL;
	struct SurfaceStorage * surface = static_cast<struct SurfaceStorage *>(rendererAllocate(sizeof(struct SurfaceStorage)));
	if(!surface)
		return NULL;
	surface->ref = 1;
	surface->width = width;
	surface->height = height;
	surface->stride = width << 2;
	surface->owndata = 0;
	surface->pixels = pixels;
	return surface;
}

void renderer_surface_destroy(struct SurfaceStorage * surface)
{
	if(surface)
	{
		if(--surface->ref == 0)
		{
			if(surface->owndata)
				rendererDeallocate(surface->pixels);
			rendererDeallocate(surface);
		}
	}
}

struct SurfaceStorage * renderer_surface_reference(struct SurfaceStorage * surface)
{
	if(surface)
	{
		++surface->ref;
		return surface;
	}
	return NULL;
}

static struct RenderPath * renderer_path_create(void)
{
	struct RenderPath * path = static_cast<struct RenderPath *>(rendererAllocate(sizeof(struct RenderPath)));
	if(!path)
		return NULL;
	path->contours = 0;
	path->start.x = 0.0;
	path->start.y = 0.0;
	renderer_array_init(path->elements);
	renderer_array_init(path->points);
	return path;
}

static void renderer_path_destroy(struct RenderPath * path)
{
	if(path)
	{
		if(path->elements.data)
			rendererDeallocate(path->elements.data);
		if(path->points.data)
			rendererDeallocate(path->points.data);
		rendererDeallocate(path);
	}
}

static inline void renderer_path_get_current_point(struct RenderPath * path, double * x, double * y)
{
	if(path->points.size == 0)
	{
		*x = 0.0;
		*y = 0.0;
	}
	else
	{
		*x = path->points.data[path->points.size - 1].x;
		*y = path->points.data[path->points.size - 1].y;
	}
}

static void renderer_path_move_to(struct RenderPath * path, double x, double y)
{
	if(!path || !renderer_array_ensure(path->elements, 1) ||
		!renderer_array_ensure(path->points, 1))
		return;

	path->elements.data[path->elements.size] = RENDERER_PATH_ELEMENT_MOVE_TO;
	path->elements.size += 1;
	path->contours += 1;
	path->points.data[path->points.size].x = x;
	path->points.data[path->points.size].y = y;
	path->points.size += 1;
	path->start.x = x;
	path->start.y = y;
}

static void renderer_path_line_to(struct RenderPath * path, double x, double y)
{
	if(!path || !renderer_array_ensure(path->elements, 1) ||
		!renderer_array_ensure(path->points, 1))
		return;

	path->elements.data[path->elements.size] = RENDERER_PATH_ELEMENT_LINE_TO;
	path->elements.size += 1;
	path->points.data[path->points.size].x = x;
	path->points.data[path->points.size].y = y;
	path->points.size += 1;
}

static void renderer_path_curve_to(struct RenderPath * path, double x1, double y1, double x2, double y2, double x3, double y3)
{
	if(!path || !renderer_array_ensure(path->elements, 1) ||
		!renderer_array_ensure(path->points, 3))
		return;

	path->elements.data[path->elements.size] = RENDERER_PATH_ELEMENT_CURVE_TO;
	path->elements.size += 1;
	struct RenderPoint * points = path->points.data + path->points.size;
	points[0].x = x1;
	points[0].y = y1;
	points[1].x = x2;
	points[1].y = y2;
	points[2].x = x3;
	points[2].y = y3;
	path->points.size += 3;
}

static void renderer_path_quad_to(struct RenderPath * path, double x1, double y1, double x2, double y2)
{
	double x, y;
	renderer_path_get_current_point(path, &x, &y);

	double cx = 2.0 / 3.0 * x1 + 1.0 / 3.0 * x;
	double cy = 2.0 / 3.0 * y1 + 1.0 / 3.0 * y;
	double cx1 = 2.0 / 3.0 * x1 + 1.0 / 3.0 * x2;
	double cy1 = 2.0 / 3.0 * y1 + 1.0 / 3.0 * y2;
	renderer_path_curve_to(path, cx, cy, cx1, cy1, x2, y2);
}

static void renderer_path_close(struct RenderPath * path)
{
	if(path->elements.size == 0)
		return;
	if(path->elements.data[path->elements.size - 1] == RENDERER_PATH_ELEMENT_CLOSE)
		return;
	if(!renderer_array_ensure(path->elements, 1) ||
		!renderer_array_ensure(path->points, 1))
		return;
	path->elements.data[path->elements.size] = RENDERER_PATH_ELEMENT_CLOSE;
	path->elements.size += 1;
	path->points.data[path->points.size].x = path->start.x;
	path->points.data[path->points.size].y = path->start.y;
	path->points.size += 1;
}

static void renderer_path_rel_move_to(struct RenderPath * path, double dx, double dy)
{
	double x, y;
	renderer_path_get_current_point(path, &x, &y);
	renderer_path_move_to(path, dx + x, dy + y);
}

static void renderer_path_rel_line_to(struct RenderPath * path, double dx, double dy)
{
	double x, y;
	renderer_path_get_current_point(path, &x, &y);
	renderer_path_line_to(path, dx + x, dy + y);
}

static void renderer_path_rel_curve_to(struct RenderPath * path, double dx1, double dy1, double dx2, double dy2, double dx3, double dy3)
{
	double x, y;
	renderer_path_get_current_point(path, &x, &y);
	renderer_path_curve_to(path, dx1 + x, dy1 + y, dx2 + x, dy2 + y, dx3 + x, dy3 + y);
}

static void renderer_path_rel_quad_to(struct RenderPath * path, double dx1, double dy1, double dx2, double dy2)
{
	double x, y;
	renderer_path_get_current_point(path, &x, &y);
	renderer_path_quad_to(path, dx1 + x, dy1 + y, dx2 + x, dy2 + y);
}

static inline void renderer_path_add_rectangle(struct RenderPath * path, double x, double y, double w, double h)
{
	renderer_path_move_to(path, x, y);
	renderer_path_line_to(path, x + w, y);
	renderer_path_line_to(path, x + w, y + h);
	renderer_path_line_to(path, x, y + h);
	renderer_path_line_to(path, x, y);
	renderer_path_close(path);
}

static inline void renderer_path_add_round_rectangle(struct RenderPath * path, double x, double y, double w, double h, double rx, double ry)
{
	rx = minimumOf(rx, w * 0.5);
	ry = minimumOf(ry, h * 0.5);

	double right = x + w;
	double bottom = y + h;
	double cpx = rx * 0.55228474983079339840;
	double cpy = ry * 0.55228474983079339840;

	renderer_path_move_to(path, x, y + ry);
	renderer_path_curve_to(path, x, y + ry - cpy, x + rx - cpx, y, x + rx, y);
	renderer_path_line_to(path, right - rx, y);
	renderer_path_curve_to(path, right - rx + cpx, y, right, y + ry - cpy, right, y + ry);
	renderer_path_line_to(path, right, bottom - ry);
	renderer_path_curve_to(path, right, bottom - ry + cpy, right - rx + cpx, bottom, right - rx, bottom);
	renderer_path_line_to(path, x + rx, bottom);
	renderer_path_curve_to(path, x + rx - cpx, bottom, x, bottom - ry + cpy, x, bottom - ry);
	renderer_path_line_to(path, x, y + ry);
	renderer_path_close(path);
}

static void renderer_path_add_ellipse(struct RenderPath * path, double cx, double cy, double rx, double ry)
{
	double left = cx - rx;
	double top = cy - ry;
	double right = cx + rx;
	double bottom = cy + ry;
	double cpx = rx * 0.55228474983079339840;
	double cpy = ry * 0.55228474983079339840;

	renderer_path_move_to(path, cx, top);
	renderer_path_curve_to(path, cx + cpx, top, right, cy - cpy, right, cy);
	renderer_path_curve_to(path, right, cy + cpy, cx + cpx, bottom, cx, bottom);
	renderer_path_curve_to(path, cx - cpx, bottom, left, cy + cpy, left, cy);
	renderer_path_curve_to(path, left, cy - cpy, cx - cpx, top, cx, top);
	renderer_path_close(path);
}

static void renderer_path_add_arc(struct RenderPath * path, double cx, double cy, double r, double a0, double a1, int ccw)
{
	double da = a1 - a0;
	if(fabs(da) > 6.28318530717958647693)
	{
		da = 6.28318530717958647693;
	}
	else if(da != 0.0 && ccw != (da < 0.0))
	{
		da += 6.28318530717958647693 * (ccw ? -1 : 1);
	}
	double ax = cx + cos(a0) * r;
	double ay = cy + sin(a0) * r;
	if(da == 0.0)
	{
		if(path->points.size == 0)
			renderer_path_move_to(path, ax, ay);
		else
			renderer_path_line_to(path, ax, ay);
		return;
	}
	int seg_n = (int)(ceil(fabs(da) / 1.57079632679489661923));
	double seg_a = da / seg_n;
	double d = (seg_a / 1.57079632679489661923) * 0.55228474983079339840 * r;
	double a = a0;
	double dx = -sin(a) * d;
	double dy = cos(a) * d;
	if(path->points.size == 0)
		renderer_path_move_to(path, ax, ay);
	else
		renderer_path_line_to(path, ax, ay);
	for(int i = 0; i < seg_n; i++)
	{
		double cp1x = ax + dx;
		double cp1y = ay + dy;
		a += seg_a;
		ax = cx + cos(a) * r;
		ay = cy + sin(a) * r;
		dx = -sin(a) * d;
		dy = cos(a) * d;
		double cp2x = ax - dx;
		double cp2y = ay - dy;
		renderer_path_curve_to(path, cp1x, cp1y, cp2x, cp2y, ax, ay);
	}
}

static inline void renderer_path_clear(struct RenderPath * path)
{
	path->elements.size = 0;
	path->points.size = 0;
	path->contours = 0;
	path->start.x = 0.0;
	path->start.y = 0.0;
}

struct CubicBezier {
	double x1; double y1;
	double x2; double y2;
	double x3; double y3;
	double x4; double y4;
};

static inline void split(struct CubicBezier * b, struct CubicBezier * first, struct CubicBezier * second)
{
	double c = (b->x2 + b->x3) * 0.5;
	first->x2 = (b->x1 + b->x2) * 0.5;
	second->x3 = (b->x3 + b->x4) * 0.5;
	first->x1 = b->x1;
	second->x4 = b->x4;
	first->x3 = (first->x2 + c) * 0.5;
	second->x2 = (second->x3 + c) * 0.5;
	first->x4 = second->x1 = (first->x3 + second->x2) * 0.5;

	c = (b->y2 + b->y3) * 0.5;
	first->y2 = (b->y1 + b->y2) * 0.5;
	second->y3 = (b->y3 + b->y4) * 0.5;
	first->y1 = b->y1;
	second->y4 = b->y4;
	first->y3 = (first->y2 + c) * 0.5;
	second->y2 = (second->y3 + c) * 0.5;
	first->y4 = second->y1 = (first->y3 + second->y2) * 0.5;
}

static inline void flatten(struct RenderPath * path, struct RenderPoint * p0, struct RenderPoint * p1, struct RenderPoint * p2, struct RenderPoint * p3)
{
	struct CubicBezier beziers[32];
	struct CubicBezier * b = beziers;

	beziers[0].x1 = p0->x;
	beziers[0].y1 = p0->y;
	beziers[0].x2 = p1->x;
	beziers[0].y2 = p1->y;
	beziers[0].x3 = p2->x;
	beziers[0].y3 = p2->y;
	beziers[0].x4 = p3->x;
	beziers[0].y4 = p3->y;
	while(b >= beziers)
	{
		double y4y1 = b->y4 - b->y1;
		double x4x1 = b->x4 - b->x1;
		double l = fabs(x4x1) + fabs(y4y1);
		double d;
		if(l > 1.0)
		{
			d = fabs((x4x1) * (b->y1 - b->y2) - (y4y1) * (b->x1 - b->x2)) + fabs((x4x1) * (b->y1 - b->y3) - (y4y1) * (b->x1 - b->x3));
		}
		else
		{
			d = fabs(b->x1 - b->x2) + fabs(b->y1 - b->y2) + fabs(b->x1 - b->x3) + fabs(b->y1 - b->y3);
			l = 1.0;
		}
		if((d < l * 0.25) || (b == beziers + 31))
		{
			renderer_path_line_to(path, b->x4, b->y4);
			--b;
		}
		else
		{
			split(b, b + 1, b);
			++b;
		}
	}
}

static inline struct RenderPath * renderer_path_clone(const struct RenderPath * path)
{
	if(!path)
		return NULL;
	struct RenderPath * result = renderer_path_create();
	if(!result || !renderer_array_ensure(result->elements, path->elements.size) ||
		!renderer_array_ensure(result->points, path->points.size))
	{
		renderer_path_destroy(result);
		return NULL;
	}

	memcpy(result->elements.data, path->elements.data, (size_t)path->elements.size * sizeof(enum PathCommand));
	memcpy(result->points.data, path->points.data, (size_t)path->points.size * sizeof(struct RenderPoint));

	result->elements.size = path->elements.size;
	result->points.size = path->points.size;
	result->contours = path->contours;
	result->start = path->start;
	return result;
}

static inline struct RenderPath * renderer_path_clone_flat(struct RenderPath * path)
{
	if(!path)
		return NULL;
	struct RenderPoint * points = path->points.data;
	struct RenderPath * result = renderer_path_create();
	if(!result)
		return NULL;
	struct RenderPoint p0;

	if(!renderer_array_ensure(result->elements, path->elements.size) ||
		!renderer_array_ensure(result->points, path->points.size))
	{
		renderer_path_destroy(result);
		return NULL;
	}
	for(int i = 0; i < path->elements.size; i++)
	{
		switch(path->elements.data[i])
		{
		case RENDERER_PATH_ELEMENT_MOVE_TO:
			renderer_path_move_to(result, points[0].x, points[0].y);
			points += 1;
			break;
		case RENDERER_PATH_ELEMENT_LINE_TO:
			renderer_path_line_to(result, points[0].x, points[0].y);
			points += 1;
			break;
		case RENDERER_PATH_ELEMENT_CURVE_TO:
			renderer_path_get_current_point(result, &p0.x, &p0.y);
			flatten(result, &p0, points, points + 1, points + 2);
			points += 3;
			break;
		case RENDERER_PATH_ELEMENT_CLOSE:
			renderer_path_line_to(result, points[0].x, points[0].y);
			points += 1;
			break;
		default:
			break;
		}
	}
	return result;
}

static struct DashPattern * renderer_dash_create(double * dashes, int ndash, double offset)
{
	if(dashes && (ndash > 0))
	{
		struct DashPattern * dash = static_cast<struct DashPattern *>(rendererAllocate(sizeof(struct DashPattern)));
		if(!dash)
			return NULL;
		dash->offset = offset;
		dash->data = static_cast<double *>(rendererAllocate((size_t)ndash * sizeof(double)));
		if(!dash->data)
		{
			rendererDeallocate(dash);
			return NULL;
		}
		dash->size = ndash;
		memcpy(dash->data, dashes, (size_t)ndash * sizeof(double));
		return dash;
	}
	return NULL;
}

static struct DashPattern * renderer_dash_clone(struct DashPattern * dash)
{
	if(dash)
		return renderer_dash_create(dash->data, dash->size, dash->offset);
	return NULL;
}

static void renderer_dash_destroy(struct DashPattern * dash)
{
	if(dash)
	{
		rendererDeallocate(dash->data);
		rendererDeallocate(dash);
	}
}

static inline struct RenderPath * renderer_dash_path(struct DashPattern * dash, struct RenderPath * path)
{
	if((dash->data == NULL) || (dash->size <= 0))
		return renderer_path_clone(path);

	int toggle = 1;
	int offset = 0;
	double phase = dash->offset;
	while(phase >= dash->data[offset])
	{
		toggle = !toggle;
		phase -= dash->data[offset];
		offset += 1;
		if(offset == dash->size)
			offset = 0;
	}

	struct RenderPath * flat = renderer_path_clone_flat(path);
	if(!flat)
		return NULL;
	struct RenderPath * result = renderer_path_create();
	if(!result || !renderer_array_ensure(result->elements, flat->elements.size) ||
		!renderer_array_ensure(result->points, flat->points.size))
	{
		renderer_path_destroy(flat);
		renderer_path_destroy(result);
		return NULL;
	}

	enum PathCommand * elements = flat->elements.data;
	enum PathCommand * end = elements + flat->elements.size;
	struct RenderPoint * points = flat->points.data;
	while(elements < end)
	{
		int itoggle = toggle;
		int ioffset = offset;
		double iphase = phase;
		double x0 = points->x;
		double y0 = points->y;
		if(itoggle)
			renderer_path_move_to(result, x0, y0);
		++elements;
		++points;
		while((elements < end) && (*elements == RENDERER_PATH_ELEMENT_LINE_TO))
		{
			double dx = points->x - x0;
			double dy = points->y - y0;
			double dist0 = sqrt(dx * dx + dy * dy);
			double dist1 = 0;
			while(dist0 - dist1 > dash->data[ioffset] - iphase)
			{
				dist1 += dash->data[ioffset] - iphase;
				double a = dist1 / dist0;
				double x = x0 + a * dx;
				double y = y0 + a * dy;
				if(itoggle)
					renderer_path_line_to(result, x, y);
				else
					renderer_path_move_to(result, x, y);
				itoggle = !itoggle;
				iphase = 0;
				ioffset += 1;
				if(ioffset == dash->size)
					ioffset = 0;
			}
			iphase += dist0 - dist1;
			x0 = points->x;
			y0 = points->y;
			if(itoggle)
				renderer_path_line_to(result, x0, y0);
			++elements;
			++points;
		}
	}
	renderer_path_destroy(flat);
	return result;
}

#define ALIGN_SIZE(size)	(((size) + 7ul) & ~7ul)
static void ft_outline_init(RasterOutline * outline, struct RendererCore * ctx, int points, int contours)
{
	size_t size_a = ALIGN_SIZE((points + contours) * sizeof(RasterVector));
	size_t size_b = ALIGN_SIZE((points + contours) * sizeof(char));
	size_t size_c = ALIGN_SIZE(contours * sizeof(int));
	size_t size_d = ALIGN_SIZE(contours * sizeof(char));
	size_t size_n = size_a + size_b + size_c + size_d;
	if(size_n > ctx->outline_size)
	{
		void * resized = rendererReallocate(ctx->outline_data, size_n);
		if(resized)
		{
			ctx->outline_data = resized;
			ctx->outline_size = size_n;
		}
	}
	if(size_n > ctx->outline_size)
	{
		memset(outline, 0, sizeof(*outline));
		return;
	}

	RasterByte * data = static_cast<RasterByte *>(ctx->outline_data);
	outline->points = (RasterVector *)(data);
	outline->tags = outline->contours_flag = NULL;
	outline->contours = NULL;
	if(data)
	{
		outline->tags = (char *)(data + size_a);
		outline->contours = (int *)(data + size_a + size_b);
		outline->contours_flag = (char*)(data + size_a + size_b + size_c);
	}
	outline->n_points = 0;
	outline->n_contours = 0;
	outline->flags = 0x0;
}

#define FT_COORD(x)			(RasterPos)((x) * 64)
static void ft_outline_move_to(RasterOutline * ft, double x, double y)
{
	ft->points[ft->n_points].x = FT_COORD(x);
	ft->points[ft->n_points].y = FT_COORD(y);
	ft->tags[ft->n_points] = RasterCURVE_TAG_ON;
	if(ft->n_points)
	{
		ft->contours[ft->n_contours] = ft->n_points - 1;
		ft->n_contours++;
	}
	ft->contours_flag[ft->n_contours] = 1;
	ft->n_points++;
}

static void ft_outline_line_to(RasterOutline * ft, double x, double y)
{
	ft->points[ft->n_points].x = FT_COORD(x);
	ft->points[ft->n_points].y = FT_COORD(y);
	ft->tags[ft->n_points] = RasterCURVE_TAG_ON;
	ft->n_points++;
}

static void ft_outline_curve_to(RasterOutline * ft, double x1, double y1, double x2, double y2, double x3, double y3)
{
	ft->points[ft->n_points].x = FT_COORD(x1);
	ft->points[ft->n_points].y = FT_COORD(y1);
	ft->tags[ft->n_points] = RasterCURVE_TAG_CUBIC;
	ft->n_points++;

	ft->points[ft->n_points].x = FT_COORD(x2);
	ft->points[ft->n_points].y = FT_COORD(y2);
	ft->tags[ft->n_points] = RasterCURVE_TAG_CUBIC;
	ft->n_points++;

	ft->points[ft->n_points].x = FT_COORD(x3);
	ft->points[ft->n_points].y = FT_COORD(y3);
	ft->tags[ft->n_points] = RasterCURVE_TAG_ON;
	ft->n_points++;
}

static void ft_outline_close(RasterOutline * ft)
{
	ft->contours_flag[ft->n_contours] = 0;
	int index = ft->n_contours ? ft->contours[ft->n_contours - 1] + 1 : 0;
	if(index == ft->n_points)
		return;

	ft->points[ft->n_points].x = ft->points[index].x;
	ft->points[ft->n_points].y = ft->points[index].y;
	ft->tags[ft->n_points] = RasterCURVE_TAG_ON;
	ft->n_points++;
}

static void ft_outline_end(RasterOutline * ft)
{
	if(ft->n_points)
	{
		ft->contours[ft->n_contours] = ft->n_points - 1;
		ft->n_contours++;
	}
}

static void ft_outline_convert(RasterOutline * outline, struct RendererCore * ctx, struct RenderPath * path, struct AffineMatrix * matrix)
{
	if(!outline || !ctx || !path || !matrix)
		return;
	ft_outline_init(outline, ctx, path->points.size, path->contours);
	if(!outline->points || !outline->tags || !outline->contours ||
		!outline->contours_flag)
		return;
	enum PathCommand * elements = path->elements.data;
	struct RenderPoint * points = path->points.data;
	struct RenderPoint p[3];
	for(int i = 0; i < path->elements.size; i++)
	{
		switch(elements[i])
		{
		case RENDERER_PATH_ELEMENT_MOVE_TO:
			renderer_matrix_map_point(matrix, &points[0], &p[0]);
			ft_outline_move_to(outline, p[0].x, p[0].y);
			points += 1;
			break;
		case RENDERER_PATH_ELEMENT_LINE_TO:
			renderer_matrix_map_point(matrix, &points[0], &p[0]);
			ft_outline_line_to(outline, p[0].x, p[0].y);
			points += 1;
			break;
		case RENDERER_PATH_ELEMENT_CURVE_TO:
			renderer_matrix_map_point(matrix, &points[0], &p[0]);
			renderer_matrix_map_point(matrix, &points[1], &p[1]);
			renderer_matrix_map_point(matrix, &points[2], &p[2]);
			ft_outline_curve_to(outline, p[0].x, p[0].y, p[1].x, p[1].y, p[2].x, p[2].y);
			points += 3;
			break;
		case RENDERER_PATH_ELEMENT_CLOSE:
			ft_outline_close(outline);
			points += 1;
			break;
		}
	}
	ft_outline_end(outline);
}

static void ft_outline_convert_dash(RasterOutline * outline, struct RendererCore * ctx, struct RenderPath * path, struct AffineMatrix * matrix, struct DashPattern * dash)
{
	struct RenderPath * dashed = renderer_dash_path(dash, path);
	if(dashed)
		ft_outline_convert(outline, ctx, dashed, matrix);
	else
		memset(outline, 0, sizeof(*outline));
	renderer_path_destroy(dashed);
}

static void generation_callback(int count, const RasterSpan * spans, void * user)
{
	struct CoverageRuns * rle = static_cast<struct CoverageRuns *>(user);
	if(!rle || !renderer_array_ensure(rle->spans, count))
		return;
	struct CoverageRun * data = rle->spans.data + rle->spans.size;
	memcpy(data, spans, (size_t)count * sizeof(struct CoverageRun));
	rle->spans.size += count;
}

static struct CoverageRuns * renderer_rle_create(void)
{
	struct CoverageRuns * rle = static_cast<struct CoverageRuns *>(rendererAllocate(sizeof(struct CoverageRuns)));
	if(!rle)
		return NULL;
	renderer_array_init(rle->spans);
	rle->x = 0;
	rle->y = 0;
	rle->w = 0;
	rle->h = 0;
	return rle;
}

static void renderer_rle_destroy(struct CoverageRuns * rle)
{
	if(rle)
	{
		rendererDeallocate(rle->spans.data);
		rendererDeallocate(rle);
	}
}

static void renderer_rle_rasterize(struct RendererCore * ctx, struct CoverageRuns * rle, struct RenderPath * path, struct AffineMatrix * m, struct RenderRect * clip, struct StrokeStyle * stroke, enum WindingRule winding)
{
	if(!ctx || !rle || !path || !m)
		return;
	RasterRaster_Params params;
	params.flags = RasterRASTER_FLAG_DIRECT | RasterRASTER_FLAG_AA;
	params.gray_spans = generation_callback;
	params.user = rle;
	if(clip)
	{
		params.flags |= RasterRASTER_FLAG_CLIP;
		params.clip_box.xMin = (RasterPos)(clip->x);
		params.clip_box.yMin = (RasterPos)(clip->y);
		params.clip_box.xMax = (RasterPos)(clip->x + clip->w);
		params.clip_box.yMax = (RasterPos)(clip->y + clip->h);
	}
	if(stroke)
	{
		RasterOutline outline;
		if(stroke->dash == NULL)
			ft_outline_convert(&outline, ctx, path, m);
		else
			ft_outline_convert_dash(&outline, ctx, path, m, stroke->dash);
		RasterStroker_LineCap ftCap;
		RasterStroker_LineJoin ftJoin;
		RasterFixed ftWidth;
		RasterFixed ftMiterLimit;

		struct RenderPoint p1 = { 0, 0 };
		struct RenderPoint p2 = { 1.41421356237309504880, 1.41421356237309504880 };
		struct RenderPoint p3;

		renderer_matrix_map_point(m, &p1, &p1);
		renderer_matrix_map_point(m, &p2, &p2);

		p3.x = p2.x - p1.x;
		p3.y = p2.y - p1.y;

		double scale = sqrt(p3.x * p3.x + p3.y * p3.y) / 2.0;

		ftWidth = (RasterFixed)(stroke->width * scale * 0.5 * (1 << 6));
		ftMiterLimit = (RasterFixed)(stroke->miterlimit * (1 << 16));

		switch(stroke->cap)
		{
		case RENDERER_LINE_CAP_SQUARE:
			ftCap = RasterSTROKER_LINECAP_SQUARE;
			break;
		case RENDERER_LINE_CAP_ROUND:
			ftCap = RasterSTROKER_LINECAP_ROUND;
			break;
		default:
			ftCap = RasterSTROKER_LINECAP_BUTT;
			break;
		}
		switch(stroke->join)
		{
		case RENDERER_LINE_JOIN_BEVEL:
			ftJoin = RasterSTROKER_LINEJOIN_BEVEL;
			break;
		case RENDERER_LINE_JOIN_ROUND:
			ftJoin = RasterSTROKER_LINEJOIN_ROUND;
			break;
		default:
			ftJoin = RasterSTROKER_LINEJOIN_MITER_FIXED;
			break;
		}
		RasterStroker stroker;
		RasterStroker_New(&stroker);
		RasterStroker_Set(stroker, ftWidth, ftCap, ftJoin, ftMiterLimit);
		RasterStroker_ParseOutline(stroker, &outline);

		RasterUInt points;
		RasterUInt contours;
		RasterStroker_GetCounts(stroker, &points, &contours);

		ft_outline_init(&outline, ctx, points, contours);
		RasterStroker_Export(stroker, &outline);
		RasterStroker_Done(stroker);

		outline.flags = RasterOUTLINE_NONE;
		params.source = &outline;
		RasterRaster_Render(&params);
	}
	else
	{
		RasterOutline outline;
		ft_outline_convert(&outline, ctx, path, m);
		switch(winding)
		{
		case RENDERER_FILL_RULE_EVEN_ODD:
			outline.flags = RasterOUTLINE_EVEN_ODD_FILL;
			break;
		default:
			outline.flags = RasterOUTLINE_NONE;
			break;
		}

		params.source = &outline;
		RasterRaster_Render(&params);
	}

	if(rle->spans.size == 0)
	{
		rle->x = 0;
		rle->y = 0;
		rle->w = 0;
		rle->h = 0;
		return;
	}

	struct CoverageRun *spans = rle->spans.data;
	int x1 = INT_MAX;
	int y1 = spans[0].y;
	int x2 = 0;
	int y2 = spans[rle->spans.size - 1].y;
	for(int i = 0; i < rle->spans.size; i++)
	{
		if(spans[i].x < x1)
			x1 = spans[i].x;
		if(spans[i].x + spans[i].len > x2)
			x2 = spans[i].x + spans[i].len;
	}

	rle->x = x1;
	rle->y = y1;
	rle->w = x2 - x1;
	rle->h = y2 - y1 + 1;
}

static struct CoverageRuns * renderer_rle_intersection(struct CoverageRuns * a, struct CoverageRuns * b)
{
	if(!a || !b)
		return NULL;
	struct CoverageRuns * result = static_cast<struct CoverageRuns *>(rendererAllocate(sizeof(struct CoverageRuns)));
	if(!result)
		return NULL;
	renderer_array_init(result->spans);
	if(!renderer_array_ensure(result->spans,
		maximumOf(a->spans.size, b->spans.size)))
	{
		renderer_rle_destroy(result);
		return NULL;
	}

	struct CoverageRun * a_spans = a->spans.data;
	struct CoverageRun * a_end = a_spans + a->spans.size;
	struct CoverageRun * b_spans = b->spans.data;
	struct CoverageRun * b_end = b_spans + b->spans.size;
	while((a_spans < a_end) && (b_spans < b_end))
	{
		if(b_spans->y > a_spans->y)
		{
			++a_spans;
			continue;
		}
		if(a_spans->y != b_spans->y)
		{
			++b_spans;
			continue;
		}
		int ax1 = a_spans->x;
		int ax2 = ax1 + a_spans->len;
		int bx1 = b_spans->x;
		int bx2 = bx1 + b_spans->len;
		if(bx1 < ax1 && bx2 < ax1)
		{
			++b_spans;
			continue;
		}
		else if(ax1 < bx1 && ax2 < bx1)
		{
			++a_spans;
			continue;
		}
		int x = maximumOf(ax1, bx1);
		int len = minimumOf(ax2, bx2) - x;
		if(len)
		{
			struct CoverageRun * span = result->spans.data + result->spans.size;
			span->x = x;
			span->len = len;
			span->y = a_spans->y;
			span->coverage = divideBy255(a_spans->coverage * b_spans->coverage);
			result->spans.size += 1;
		}
		if(ax2 < bx2)
		{
			++a_spans;
		}
		else
		{
			++b_spans;
		}
	}
	if(result->spans.size == 0)
	{
		result->x = 0;
		result->y = 0;
		result->w = 0;
		result->h = 0;
		return result;
	}
	struct CoverageRun * spans = result->spans.data;
	int x1 = INT_MAX;
	int y1 = spans[0].y;
	int x2 = 0;
	int y2 = spans[result->spans.size - 1].y;
	for(int i = 0; i < result->spans.size; i++)
	{
		if(spans[i].x < x1)
			x1 = spans[i].x;
		if(spans[i].x + spans[i].len > x2)
			x2 = spans[i].x + spans[i].len;
	}
	result->x = x1;
	result->y = y1;
	result->w = x2 - x1;
	result->h = y2 - y1 + 1;

	return result;
}

static void renderer_rle_clip_path(struct CoverageRuns * rle, struct CoverageRuns * clip)
{
	if(rle && clip)
	{
		struct CoverageRuns * result = renderer_rle_intersection(rle, clip);
		if(!result)
			return;
		if(!renderer_array_ensure(rle->spans, result->spans.size))
		{
			renderer_rle_destroy(result);
			return;
		}
		memcpy(rle->spans.data, result->spans.data, (size_t)result->spans.size * sizeof(struct CoverageRun));
		rle->spans.size = result->spans.size;
		rle->x = result->x;
		rle->y = result->y;
		rle->w = result->w;
		rle->h = result->h;
		renderer_rle_destroy(result);
	}
}

static struct CoverageRuns * renderer_rle_clone(struct CoverageRuns * rle)
{
	if(rle)
	{
		struct CoverageRuns * result = static_cast<struct CoverageRuns *>(rendererAllocate(sizeof(struct CoverageRuns)));
		if(!result)
			return NULL;
		renderer_array_init(result->spans);
		if(!renderer_array_ensure(result->spans, rle->spans.size))
		{
			renderer_rle_destroy(result);
			return NULL;
		}
		memcpy(result->spans.data, rle->spans.data, (size_t)rle->spans.size * sizeof(struct CoverageRun));
		result->spans.size = rle->spans.size;
		result->x = rle->x;
		result->y = rle->y;
		result->w = rle->w;
		result->h = rle->h;
		return result;
	}
	return NULL;
}

static inline void renderer_rle_clear(struct CoverageRuns * rle)
{
	rle->spans.size = 0;
	rle->x = 0;
	rle->y = 0;
	rle->w = 0;
	rle->h = 0;
}

static void renderer_gradient_init_linear(struct GradientPaint * gradient, double x1, double y1, double x2, double y2)
{
	gradient->type = RENDERER_GRADIENT_TYPE_LINEAR;
	gradient->spread = RENDERER_SPREAD_METHOD_PAD;
	gradient->opacity = 1.0;
	gradient->stops.size = 0;
	renderer_matrix_init_identity(&gradient->matrix);
	renderer_gradient_set_values_linear(gradient, x1, y1, x2, y2);
}

static void renderer_gradient_init_radial(struct GradientPaint * gradient, double cx, double cy, double cr, double fx, double fy, double fr)
{
	gradient->type = RENDERER_GRADIENT_TYPE_RADIAL;
	gradient->spread = RENDERER_SPREAD_METHOD_PAD;
	gradient->opacity = 1.0;
	gradient->stops.size = 0;
	renderer_matrix_init_identity(&gradient->matrix);
	renderer_gradient_set_values_radial(gradient, cx, cy, cr, fx, fy, fr);
}

void renderer_gradient_set_values_linear(struct GradientPaint * gradient, double x1, double y1, double x2, double y2)
{
	gradient->values[0] = x1;
	gradient->values[1] = y1;
	gradient->values[2] = x2;
	gradient->values[3] = y2;
}

void renderer_gradient_set_values_radial(struct GradientPaint * gradient, double cx, double cy, double cr, double fx, double fy, double fr)
{
	gradient->values[0] = cx;
	gradient->values[1] = cy;
	gradient->values[2] = cr;
	gradient->values[3] = fx;
	gradient->values[4] = fy;
	gradient->values[5] = fr;
}

void renderer_gradient_set_spread(struct GradientPaint * gradient, enum GradientSpread spread)
{
	gradient->spread = spread;
}

void renderer_gradient_set_matrix(struct GradientPaint * gradient, struct AffineMatrix * m)
{
	memcpy(&gradient->matrix, m, sizeof(struct AffineMatrix));
}

void renderer_gradient_set_opacity(struct GradientPaint * gradient, double opacity)
{
	gradient->opacity = clampValue(opacity, 0.0, 1.0);
}

void renderer_gradient_add_stop_rgb(struct GradientPaint * gradient, double offset, double r, double g, double b)
{
	renderer_gradient_add_stop_rgba(gradient, offset, r, g, b, 1.0);
}

void renderer_gradient_add_stop_rgba(struct GradientPaint * gradient, double offset, double r, double g, double b, double a)
{
	if(offset < 0.0)
		offset = 0.0;
	if(offset > 1.0)
		offset = 1.0;
	if(!renderer_array_ensure(gradient->stops, 1))
		return;
	struct GradientStop * stops = gradient->stops.data;
	int nstops = gradient->stops.size;
	int i;
	for(i = 0; i < nstops; i++)
	{
		if(offset < stops[i].offset)
		{
			memmove(&stops[i + 1], &stops[i], (size_t)(nstops - i) * sizeof(struct GradientStop));
			break;
		}
	}
	struct GradientStop * stop = &stops[i];
	stop->offset = offset;
	renderer_color_init_rgba(&stop->color, r, g, b, a);
	gradient->stops.size += 1;
}

void renderer_gradient_add_stop_color(struct GradientPaint * gradient, double offset, struct RenderColor * color)
{
	renderer_gradient_add_stop_rgba(gradient, offset, color->r, color->g, color->b, color->a);
}

void renderer_gradient_add_stop(struct GradientPaint * gradient, struct GradientStop * stop)
{
	renderer_gradient_add_stop_rgba(gradient, stop->offset, stop->color.r, stop->color.g, stop->color.b, stop->color.a);
}

void renderer_gradient_clear_stops(struct GradientPaint * gradient)
{
	gradient->stops.size = 0;
}

static void renderer_gradient_copy(struct GradientPaint * gradient, struct GradientPaint * source)
{
	gradient->type = source->type;
	gradient->spread = source->spread;
	gradient->matrix = source->matrix;
	gradient->opacity = source->opacity;
	if(!renderer_array_ensure(gradient->stops, source->stops.size))
	{
		gradient->stops.size = 0;
		return;
	}
	memcpy(gradient->values, source->values, sizeof(source->values));
	memcpy(gradient->stops.data, source->stops.data, source->stops.size * sizeof(struct GradientStop));
	gradient->stops.size = source->stops.size;
}

static void renderer_gradient_destroy(struct GradientPaint * gradient)
{
	if(gradient->stops.data)
		rendererDeallocate(gradient->stops.data);
}

static void renderer_texture_init(struct TexturePaint * texture, struct SurfaceStorage * surface, enum TextureTiling type)
{
	surface = renderer_surface_reference(surface);
	renderer_surface_destroy(texture->surface);
	texture->type = type;
	texture->surface = surface;
	texture->opacity = 1.0;
	renderer_matrix_init_identity(&texture->matrix);
}

void renderer_texture_set_type(struct TexturePaint * texture, enum TextureTiling type)
{
	texture->type = type;
}

void renderer_texture_set_matrix(struct TexturePaint * texture, struct AffineMatrix * m)
{
	memcpy(&texture->matrix, m, sizeof(struct AffineMatrix));
}

void renderer_texture_set_surface(struct TexturePaint * texture, struct SurfaceStorage * surface)
{
	surface = renderer_surface_reference(surface);
	renderer_surface_destroy(texture->surface);
	texture->surface = surface;
}

void renderer_texture_set_opacity(struct TexturePaint * texture, double opacity)
{
	texture->opacity = clampValue(opacity, 0.0, 1.0);
}

static void renderer_texture_copy(struct TexturePaint * texture, struct TexturePaint * source)
{
	struct SurfaceStorage * surface = renderer_surface_reference(source->surface);
	renderer_surface_destroy(texture->surface);
	texture->type = source->type;
	texture->surface = surface;
	texture->opacity = source->opacity;
	texture->matrix = source->matrix;
}

static void renderer_texture_destroy(struct TexturePaint * texture)
{
	renderer_surface_destroy(texture->surface);
}

static void renderer_paint_init(struct RenderPaint * paint)
{
	paint->type = RENDERER_PAINT_TYPE_COLOR;
	paint->texture.surface = NULL;
	renderer_array_init(paint->gradient.stops);
	renderer_color_init_rgba(&paint->color, 0, 0, 0, 1.0);
}

static void renderer_paint_destroy(struct RenderPaint * paint)
{
	renderer_texture_destroy(&paint->texture);
	renderer_gradient_destroy(&paint->gradient);
}

static void renderer_paint_copy(struct RenderPaint * paint, struct RenderPaint * source)
{
	paint->type = source->type;
	switch(source->type)
	{
	case RENDERER_PAINT_TYPE_COLOR:
		paint->color = source->color;
		break;
	case RENDERER_PAINT_TYPE_GRADIENT:
		renderer_gradient_copy(&paint->gradient, &source->gradient);
		break;
	case RENDERER_PAINT_TYPE_TEXTURE:
		renderer_texture_copy(&paint->texture, &source->texture);
		break;
	default:
		break;
	}
}

struct GradientBlendData {
	enum GradientSpread spread;
	struct AffineMatrix matrix;
	uint32_t colortable[1024];
	union {
		struct {
			double x1, y1;
			double x2, y2;
		} linear;
		struct {
			double cx, cy, cr;
			double fx, fy, fr;
		} radial;
	};
};

struct TextureBlendData {
	struct AffineMatrix matrix;
	int width;
	int height;
	int stride;
	int alpha;
	void * pixels;
};

struct LinearGradientValues {
	double dx;
	double dy;
	double l;
	double off;
};

struct RadialGradientValues {
	double dx;
	double dy;
	double dr;
	double sqrfr;
	double a;
	double inv2a;
	int extended;
};

static inline uint32_t premultiply_color(struct RenderColor * color, double opacity)
{
	uint32_t alpha = (uint8_t)(color->a * opacity * 255);
	uint32_t pr = (uint8_t)(color->r * alpha);
	uint32_t pg = (uint8_t)(color->g * alpha);
	uint32_t pb = (uint8_t)(color->b * alpha);
	return (alpha << 24) | (pr << 16) | (pg << 8) | (pb);
}

static inline uint32_t combine_opacity(struct RenderColor * color, double opacity)
{
	uint32_t a = (uint8_t)(color->a * opacity * 255);
	uint32_t r = (uint8_t)(color->r * 255);
	uint32_t g = (uint8_t)(color->g * 255);
	uint32_t b = (uint8_t)(color->b * 255);
	return (a << 24) | (r << 16) | (g << 8) | (b);
}

static inline uint32_t premultiply_pixel(uint32_t color)
{
	uint32_t a = alphaOf(color);
	uint32_t r = (color >> 16) & 0xff;
	uint32_t g = (color >>  8) & 0xff;
	uint32_t b = (color >>  0) & 0xff;
	uint32_t pr = (r * a) / 255;
	uint32_t pg = (g * a) / 255;
	uint32_t pb = (b * a) / 255;
	return (a << 24) | (pr << 16) | (pg << 8) | (pb);
}

static inline uint32_t interpolate_pixel(uint32_t x, uint32_t a, uint32_t y, uint32_t b)
{
	uint32_t t = (x & 0xff00ff) * a + (y & 0xff00ff) * b;
	t = (t + ((t >> 8) & 0xff00ff) + 0x800080) >> 8;
	t &= 0xff00ff;
	x = ((x >> 8) & 0xff00ff) * a + ((y >> 8) & 0xff00ff) * b;
	x = (x + ((x >> 8) & 0xff00ff) + 0x800080);
	x &= 0xff00ff00;
	x |= t;
	return x;
}

void RENDERER_OVERRIDABLE renderer_memfill32(uint32_t * dst, uint32_t val, int len)
{
	for(int i = 0; i < len; i++)
		dst[i] = val;
}

static inline int gradient_clamp(struct GradientBlendData * gradient, int ipos)
{
	switch(gradient->spread)
	{
	case RENDERER_SPREAD_METHOD_PAD:
		if(ipos < 0)
			ipos = 0;
		else if(ipos >= 1024)
			ipos = 1024 - 1;
		break;
	case RENDERER_SPREAD_METHOD_REFLECT:
		ipos = ipos % 2048;
		ipos = ipos < 0 ? 2048 + ipos : ipos;
		ipos = ipos >= 1024 ? 2048 - 1 - ipos : ipos;
		break;
	case RENDERER_SPREAD_METHOD_REPEAT:
		ipos = ipos % 1024;
		ipos = ipos < 0 ? 1024 + ipos : ipos;
		break;
	default:
		break;
	}
	return ipos;
}

#define FIXPT_BITS	(8)
#define FIXPT_SIZE	(1 << FIXPT_BITS)

static inline uint32_t gradient_pixel_fixed(struct GradientBlendData * gradient, int fixed_pos)
{
	int ipos = (fixed_pos + (FIXPT_SIZE / 2)) >> FIXPT_BITS;
	return gradient->colortable[gradient_clamp(gradient, ipos)];
}

static inline uint32_t gradient_pixel(struct GradientBlendData * gradient, double pos)
{
	int ipos = (int)(pos * (1024 - 1) + 0.5);
	return gradient->colortable[gradient_clamp(gradient, ipos)];
}

static inline void fetch_linear_gradient(uint32_t * buffer, struct LinearGradientValues * v, struct GradientBlendData * gradient, int y, int x, int length)
{
	double t, inc;
	double rx = 0, ry = 0;

	if(v->l == 0.0)
	{
		t = inc = 0;
	}
	else
	{
		rx = gradient->matrix.c * (y + 0.5) + gradient->matrix.a * (x + 0.5) + gradient->matrix.tx;
		ry = gradient->matrix.d * (y + 0.5) + gradient->matrix.b * (x + 0.5) + gradient->matrix.ty;
		t = v->dx * rx + v->dy * ry + v->off;
		inc = v->dx * gradient->matrix.a + v->dy * gradient->matrix.b;
		t *= (1024 - 1);
		inc *= (1024 - 1);
	}
	uint32_t * end = buffer + length;
	if((inc > -1e-5) && (inc < 1e-5))
	{
		renderer_memfill32(buffer, gradient_pixel_fixed(gradient, (int)(t * FIXPT_SIZE)), length);
	}
	else
	{
		if(t + inc * length < (double)(INT_MAX >> (FIXPT_BITS + 1)) && t + inc * length > (double)(INT_MIN >> (FIXPT_BITS + 1)))
		{
			int t_fixed = (int)(t * FIXPT_SIZE);
			int inc_fixed = (int)(inc * FIXPT_SIZE);
			while(buffer < end)
			{
				*buffer = gradient_pixel_fixed(gradient, t_fixed);
				t_fixed += inc_fixed;
				++buffer;
			}
		}
		else
		{
			while(buffer < end)
			{
				*buffer = gradient_pixel(gradient, t / 1024);
				t += inc;
				++buffer;
			}
		}
	}
}

static inline void fetch_radial_gradient(uint32_t * buffer, struct RadialGradientValues * v, struct GradientBlendData * gradient, int y, int x, int length)
{
	if(v->a == 0.0)
	{
		renderer_memfill32(buffer, 0, length);
		return;
	}

	double rx = gradient->matrix.c * (y + 0.5) + gradient->matrix.tx + gradient->matrix.a * (x + 0.5);
	double ry = gradient->matrix.d * (y + 0.5) + gradient->matrix.ty + gradient->matrix.b * (x + 0.5);
	rx -= gradient->radial.fx;
	ry -= gradient->radial.fy;

	double inv_a = 1.0 / (2.0 * v->a);
	double delta_rx = gradient->matrix.a;
	double delta_ry = gradient->matrix.b;

	double b = 2 * (v->dr * gradient->radial.fr + rx * v->dx + ry * v->dy);
	double delta_b = 2 * (delta_rx * v->dx + delta_ry * v->dy);
	double b_delta_b = 2 * b * delta_b;
	double delta_b_delta_b = 2 * delta_b * delta_b;

	double bb = b * b;
	double delta_bb = delta_b * delta_b;

	b *= inv_a;
	delta_b *= inv_a;

	double rxrxryry = rx * rx + ry * ry;
	double delta_rxrxryry = delta_rx * delta_rx + delta_ry * delta_ry;
	double rx_plus_ry = 2 * (rx * delta_rx + ry * delta_ry);
	double delta_rx_plus_ry = 2 * delta_rxrxryry;

	inv_a *= inv_a;

	double det = (bb - 4 * v->a * (v->sqrfr - rxrxryry)) * inv_a;
	double delta_det = (b_delta_b + delta_bb + 4 * v->a * (rx_plus_ry + delta_rxrxryry)) * inv_a;
	double delta_delta_det = (delta_b_delta_b + 4 * v->a * delta_rx_plus_ry) * inv_a;

	uint32_t * end = buffer + length;
	if(v->extended)
	{
		while(buffer < end)
		{
			uint32_t result = 0;
			det = fabs(det) < DBL_EPSILON ? 0.0 : det;
			if(det >= 0)
			{
				double w = sqrt(det) - b;
				if(gradient->radial.fr + v->dr * w >= 0)
					result = gradient_pixel(gradient, w);
			}
			*buffer = result;
			det += delta_det;
			delta_det += delta_delta_det;
			b += delta_b;
			++buffer;
		}
	}
	else
	{
		while(buffer < end)
		{
			det = fabs(det) < DBL_EPSILON ? 0.0 : det;
			uint32_t result = 0;
			if(det >= 0)
				result = gradient_pixel(gradient, sqrt(det) - b);
			*buffer++ = result;
			det += delta_det;
			delta_det += delta_delta_det;
			b += delta_b;
		}
	}
}

void RENDERER_OVERRIDABLE renderer_comp_solid_source(uint32_t * dst, int len, uint32_t color, uint32_t alpha)
{
	if(alpha == 255)
	{
		renderer_memfill32(dst, color, len);
	}
	else
	{
		uint32_t ialpha = 255 - alpha;
		color = byteMultiply(color, alpha);
		for(int i = 0; i < len; i++)
			dst[i] = color + byteMultiply(dst[i], ialpha);
	}
}

void RENDERER_OVERRIDABLE renderer_comp_solid_source_over(uint32_t * dst, int len, uint32_t color, uint32_t alpha)
{
	if((alpha & alphaOf(color)) == 255)
	{
		renderer_memfill32(dst, color, len);
	}
	else
	{
		if(alpha != 255)
			color = byteMultiply(color, alpha);
		uint32_t ialpha = 255 - alphaOf(color);
		for(int i = 0; i < len; i++)
			dst[i] = color + byteMultiply(dst[i], ialpha);
	}
}

void RENDERER_OVERRIDABLE renderer_comp_solid_destination_in(uint32_t * dst, int len, uint32_t color, uint32_t alpha)
{
	uint32_t a = alphaOf(color);
	if(alpha != 255)
		a = byteMultiply(a, alpha) + 255 - alpha;
	for(int i = 0; i < len; i++)
		dst[i] = byteMultiply(dst[i], a);
}

void RENDERER_OVERRIDABLE renderer_comp_solid_destination_out(uint32_t * dst, int len, uint32_t color, uint32_t alpha)
{
	uint32_t a = alphaOf(~color);
	if(alpha != 255)
		a = byteMultiply(a, alpha) + 255 - alpha;
	for(int i = 0; i < len; i++)
		dst[i] = byteMultiply(dst[i], a);
}

void RENDERER_OVERRIDABLE renderer_comp_source(uint32_t * dst, int len, uint32_t * src, uint32_t alpha)
{
	if(alpha == 255)
	{
		memcpy(dst, src, (size_t)(len) * sizeof(uint32_t));
	}
	else
	{
		uint32_t ialpha = 255 - alpha;
		for(int i = 0; i < len; i++)
			dst[i] = interpolate_pixel(src[i], alpha, dst[i], ialpha);
	}
}

void RENDERER_OVERRIDABLE renderer_comp_source_over(uint32_t * dst, int len, uint32_t * src, uint32_t alpha)
{
	uint32_t s, sia;
	if(alpha == 255)
	{
		for(int i = 0; i < len; i++)
		{
			s = src[i];
			if(s >= 0xff000000)
				dst[i] = s;
			else if(s != 0)
			{
				sia = alphaOf(~s);
				dst[i] = s + byteMultiply(dst[i], sia);
			}
		}
	}
	else
	{
		for(int i = 0; i < len; i++)
		{
			s = byteMultiply(src[i], alpha);
			sia = alphaOf(~s);
			dst[i] = s + byteMultiply(dst[i], sia);
		}
	}
}

void RENDERER_OVERRIDABLE renderer_comp_destination_in(uint32_t * dst, int len, uint32_t * src, uint32_t alpha)
{
	if(alpha == 255)
	{
		for(int i = 0; i < len; i++)
			dst[i] = byteMultiply(dst[i], alphaOf(src[i]));
	}
	else
	{
		uint32_t cia = 255 - alpha;
		uint32_t a;
		for(int i = 0; i < len; i++)
		{
			a = byteMultiply(alphaOf(src[i]), alpha) + cia;
			dst[i] = byteMultiply(dst[i], a);
		}
	}
}

void RENDERER_OVERRIDABLE renderer_comp_destination_out(uint32_t * dst, int len, uint32_t * src, uint32_t alpha)
{
	if(alpha == 255)
	{
		for(int i = 0; i < len; i++)
			dst[i] = byteMultiply(dst[i], alphaOf(~src[i]));
	}
	else
	{
		uint32_t cia = 255 - alpha;
		uint32_t sia;
		for(int i = 0; i < len; i++)
		{
			sia = byteMultiply(alphaOf(~src[i]), alpha) + cia;
			dst[i] = byteMultiply(dst[i], sia);
		}
	}
}

typedef void (*SolidCompositor)(uint32_t * dst, int len, uint32_t color, uint32_t alpha);
static const SolidCompositor renderer_comp_solid_map[] = {
	renderer_comp_solid_source,
	renderer_comp_solid_source_over,
	renderer_comp_solid_destination_in,
	renderer_comp_solid_destination_out,
};

typedef void (*ImageCompositor)(uint32_t * dst, int len, uint32_t * src, uint32_t alpha);
static const ImageCompositor renderer_comp_map[] = {
	renderer_comp_source,
	renderer_comp_source_over,
	renderer_comp_destination_in,
	renderer_comp_destination_out,
};

static inline void blend_solid(struct SurfaceStorage * surface, enum BlendOperator op, struct CoverageRuns * rle, uint32_t solid)
{
	SolidCompositor func = renderer_comp_solid_map[op];
	int count = rle->spans.size;
	struct CoverageRun * spans = rle->spans.data;
	while(count--)
	{
		uint32_t * target = reinterpret_cast<uint32_t *>(static_cast<uint8_t *>(surface->pixels) + spans->y * surface->stride) + spans->x;
		func(target, spans->len, solid, spans->coverage);
		++spans;
	}
}

static inline void blend_linear_gradient(struct SurfaceStorage * surface, enum BlendOperator op, struct CoverageRuns * rle, struct GradientBlendData * gradient)
{
	ImageCompositor func = renderer_comp_map[op];
	uint32_t buffer[1024];

	struct LinearGradientValues v;
	v.dx = gradient->linear.x2 - gradient->linear.x1;
	v.dy = gradient->linear.y2 - gradient->linear.y1;
	v.l = v.dx * v.dx + v.dy * v.dy;
	v.off = 0.0;
	if(v.l != 0.0)
	{
		v.dx /= v.l;
		v.dy /= v.l;
		v.off = -v.dx * gradient->linear.x1 - v.dy * gradient->linear.y1;
	}

	int count = rle->spans.size;
	struct CoverageRun * spans = rle->spans.data;
	while(count--)
	{
		int length = spans->len;
		int x = spans->x;
		while(length)
		{
			int l = minimumOf(length, 1024);
			fetch_linear_gradient(buffer, &v, gradient, spans->y, x, l);
			uint32_t * target = reinterpret_cast<uint32_t *>(static_cast<uint8_t *>(surface->pixels) + spans->y * surface->stride) + x;
			func(target, l, buffer, spans->coverage);
			x += l;
			length -= l;
		}
		++spans;
	}
}

static inline void blend_radial_gradient(struct SurfaceStorage * surface, enum BlendOperator op, struct CoverageRuns * rle, struct GradientBlendData * gradient)
{
	ImageCompositor func = renderer_comp_map[op];
	uint32_t buffer[1024];

	struct RadialGradientValues v;
	v.dx = gradient->radial.cx - gradient->radial.fx;
	v.dy = gradient->radial.cy - gradient->radial.fy;
	v.dr = gradient->radial.cr - gradient->radial.fr;
	v.sqrfr = gradient->radial.fr * gradient->radial.fr;
	v.a = v.dr * v.dr - v.dx * v.dx - v.dy * v.dy;
	v.inv2a = 1.0 / (2.0 * v.a);
	v.extended = gradient->radial.fr != 0.0 || v.a <= 0.0;

	int count = rle->spans.size;
	struct CoverageRun * spans = rle->spans.data;
	while(count--)
	{
		int length = spans->len;
		int x = spans->x;
		while(length)
		{
			int l = minimumOf(length, 1024);
			fetch_radial_gradient(buffer, &v, gradient, spans->y, x, l);
			uint32_t * target = reinterpret_cast<uint32_t *>(static_cast<uint8_t *>(surface->pixels) + spans->y * surface->stride) + x;
			func(target, l, buffer, spans->coverage);
			x += l;
			length -= l;
		}
		++spans;
	}
}

#define FIXED_SCALE (1 << 16)
static inline void blend_untransformed_argb(struct SurfaceStorage * surface, enum BlendOperator op, struct CoverageRuns * rle, struct TextureBlendData * texture)
{
	ImageCompositor func = renderer_comp_map[op];

	int image_width = texture->width;
	int image_height = texture->height;
	int xoff = (int)(texture->matrix.tx);
	int yoff = (int)(texture->matrix.ty);
	int count = rle->spans.size;
	struct CoverageRun * spans = rle->spans.data;
	while(count--)
	{
		int x = spans->x;
		int length = spans->len;
		int sx = xoff + x;
		int sy = yoff + spans->y;
		if(sy >= 0 && sy < image_height && sx < image_width)
		{
			if(sx < 0)
			{
				x -= sx;
				length += sx;
				sx = 0;
			}
			if(sx + length > image_width)
				length = image_width - sx;
			if(length > 0)
			{
				int coverage = (spans->coverage * texture->alpha) >> 8;
				uint32_t * src = reinterpret_cast<uint32_t *>(static_cast<uint8_t *>(texture->pixels) + sy * texture->stride) + sx;
				uint32_t * dst = reinterpret_cast<uint32_t *>(static_cast<uint8_t *>(surface->pixels) + spans->y * surface->stride) + x;
				func(dst, length, src, coverage);
			}
		}
		++spans;
	}
}

static inline void blend_transformed_argb(struct SurfaceStorage * surface, enum BlendOperator op, struct CoverageRuns * rle, struct TextureBlendData * texture)
{
	ImageCompositor func = renderer_comp_map[op];
	uint32_t buffer[1024];

	int image_width = texture->width;
	int image_height = texture->height;
	int fdx = (int)(texture->matrix.a * FIXED_SCALE);
	int fdy = (int)(texture->matrix.b * FIXED_SCALE);
	int count = rle->spans.size;
	struct CoverageRun * spans = rle->spans.data;
	while(count--)
	{
		uint32_t * target = reinterpret_cast<uint32_t *>(static_cast<uint8_t *>(surface->pixels) + spans->y * surface->stride) + spans->x;
		double cx = spans->x + 0.5;
		double cy = spans->y + 0.5;
		int x = (int)((texture->matrix.c * cy + texture->matrix.a * cx + texture->matrix.tx) * FIXED_SCALE);
		int y = (int)((texture->matrix.d * cy + texture->matrix.b * cx + texture->matrix.ty) * FIXED_SCALE);
		int length = spans->len;
		int coverage = (spans->coverage * texture->alpha) >> 8;
		while(length)
		{
			int l = minimumOf(length, 1024);
			uint32_t * end = buffer + l;
			uint32_t * b = buffer;
			int start = 0;
			int clen = 0;
			while(b < end)
			{
				int px = x >> 16;
				int py = y >> 16;
				if(((unsigned int)px < (unsigned int)image_width) && ((unsigned int)py < (unsigned int)image_height))
				{
					*b = reinterpret_cast<uint32_t *>(static_cast<uint8_t *>(texture->pixels) + py * texture->stride)[px];
					clen++;
				}
				x += fdx;
				y += fdy;
				++b;
				if(clen == 0)
					start++;
			}
			func(target + start, clen, buffer + start, coverage);
			target += l;
			length -= l;
		}
		++spans;
	}
}

static inline void blend_untransformed_tiled_argb(struct SurfaceStorage * surface, enum BlendOperator op, struct CoverageRuns * rle, struct TextureBlendData * texture)
{
	ImageCompositor func = renderer_comp_map[op];

	int image_width = texture->width;
	int image_height = texture->height;
	int xoff = (int)(texture->matrix.tx) % image_width;
	int yoff = (int)(texture->matrix.ty) % image_height;
	if(xoff < 0)
		xoff += image_width;
	if(yoff < 0)
		yoff += image_height;
	int count = rle->spans.size;
	struct CoverageRun * spans = rle->spans.data;
	while(count--)
	{
		int x = spans->x;
		int length = spans->len;
		int sx = (xoff + spans->x) % image_width;
		int sy = (spans->y + yoff) % image_height;
		if(sx < 0)
			sx += image_width;
		if(sy < 0)
			sy += image_height;
		int coverage = (spans->coverage * texture->alpha) >> 8;
		while(length)
		{
			int l = minimumOf(image_width - sx, length);
			if(1024 < l)
				l = 1024;
			uint32_t * src = reinterpret_cast<uint32_t *>(static_cast<uint8_t *>(texture->pixels) + sy * texture->stride) + sx;
			uint32_t * dst = reinterpret_cast<uint32_t *>(static_cast<uint8_t *>(surface->pixels) + spans->y * surface->stride) + x;
			func(dst, l, src, coverage);
			x += l;
			length -= l;
			sx = 0;
		}
		++spans;
	}
}

static inline void blend_transformed_tiled_argb(struct SurfaceStorage * surface, enum BlendOperator op, struct CoverageRuns * rle, struct TextureBlendData * texture)
{
	ImageCompositor func = renderer_comp_map[op];
	uint32_t buffer[1024];

	int image_width = texture->width;
	int image_height = texture->height;
	int scanline_offset = texture->stride / 4;
	int fdx = (int)(texture->matrix.a * FIXED_SCALE);
	int fdy = (int)(texture->matrix.b * FIXED_SCALE);
	int count = rle->spans.size;
	struct CoverageRun * spans = rle->spans.data;
	while(count--)
	{
		uint32_t * target = reinterpret_cast<uint32_t *>(static_cast<uint8_t *>(surface->pixels) + spans->y * surface->stride) + spans->x;
		uint32_t * image_bits = (uint32_t *)texture->pixels;
		double cx = spans->x + 0.5;
		double cy = spans->y + 0.5;
		int x = (int)((texture->matrix.c * cy + texture->matrix.a * cx + texture->matrix.tx) * FIXED_SCALE);
		int y = (int)((texture->matrix.d * cy + texture->matrix.b * cx + texture->matrix.ty) * FIXED_SCALE);
		int coverage = (spans->coverage * texture->alpha) >> 8;
		int length = spans->len;
		while(length)
		{
			int l = minimumOf(length, 1024);
			uint32_t * end = buffer + l;
			uint32_t * b = buffer;
			int px16 = x % (image_width << 16);
			int py16 = y % (image_height << 16);
			int px_delta = fdx % (image_width << 16);
			int py_delta = fdy % (image_height << 16);
			while(b < end)
			{
				if(px16 < 0)
					px16 += image_width << 16;
				if(py16 < 0)
					py16 += image_height << 16;
				int px = px16 >> 16;
				int py = py16 >> 16;
				int y_offset = py * scanline_offset;

				*b = image_bits[y_offset + px];
				x += fdx;
				y += fdy;
				px16 += px_delta;
				if(px16 >= image_width << 16)
					px16 -= image_width << 16;
				py16 += py_delta;
				if(py16 >= image_height << 16)
					py16 -= image_height << 16;
				++b;
			}
			func(target, l, buffer, coverage);
			target += l;
			length -= l;
		}
		++spans;
	}
}

static inline void renderer_blend_color(struct RendererCore * ctx, struct CoverageRuns * rle, struct RenderColor * color)
{
	if(color)
	{
		struct RendererState * state = ctx->state;
		uint32_t solid = premultiply_color(color, state->opacity);
		if((alphaOf(solid) == 255) && (state->op == RENDERER_OPERATOR_SRC_OVER))
			blend_solid(ctx->surface, RENDERER_OPERATOR_SRC, rle, solid);
		else
			blend_solid(ctx->surface, state->op, rle, solid);
	}
}

static inline void renderer_blend_gradient(struct RendererCore * ctx, struct CoverageRuns * rle, struct GradientPaint * gradient)
{
	if(gradient && (gradient->stops.size > 0))
	{
		struct RendererState * state = ctx->state;
		struct GradientBlendData data;
		int i, pos = 0, nstop = gradient->stops.size;
		struct GradientStop *curr, *next, *start, *last;
		uint32_t curr_color, next_color, last_color;
		uint32_t dist, idist;
		double delta, t, incr, fpos;
		double opacity = state->opacity * gradient->opacity;

		start = gradient->stops.data;
		curr = start;
		curr_color = combine_opacity(&curr->color, opacity);

		data.colortable[pos] = premultiply_pixel(curr_color);
		++pos;
		incr = 1.0 / 1024;
		fpos = 1.5 * incr;

		while(fpos <= curr->offset)
		{
			data.colortable[pos] = data.colortable[pos - 1];
			++pos;
			fpos += incr;
		}
		for(i = 0; i < nstop - 1; i++)
		{
			curr = (start + i);
			next = (start + i + 1);
			delta = 1.0 / (next->offset - curr->offset);
			next_color = combine_opacity(&next->color, opacity);
			while(fpos < next->offset && pos < 1024)
			{
				t = (fpos - curr->offset) * delta;
				dist = (uint32_t)(255 * t);
				idist = 255 - dist;
				data.colortable[pos] = premultiply_pixel(interpolate_pixel(curr_color, idist, next_color, dist));
				++pos;
				fpos += incr;
			}
			curr_color = next_color;
		}

		last = start + nstop - 1;
		last_color = premultiply_color(&last->color, opacity);
		for(; pos < 1024; ++pos)
			data.colortable[pos] = last_color;

		data.spread = gradient->spread;
		data.matrix = gradient->matrix;
		renderer_matrix_multiply(&data.matrix, &data.matrix, &state->matrix);
		renderer_matrix_invert(&data.matrix);

		if(gradient->type == RENDERER_GRADIENT_TYPE_LINEAR)
		{
			data.linear.x1 = gradient->values[0];
			data.linear.y1 = gradient->values[1];
			data.linear.x2 = gradient->values[2];
			data.linear.y2 = gradient->values[3];
			blend_linear_gradient(ctx->surface, state->op, rle, &data);
		}
		else
		{
			data.radial.cx = gradient->values[0];
			data.radial.cy = gradient->values[1];
			data.radial.cr = gradient->values[2];
			data.radial.fx = gradient->values[3];
			data.radial.fy = gradient->values[4];
			data.radial.fr = gradient->values[5];
			blend_radial_gradient(ctx->surface, state->op, rle, &data);
		}
	}
}

static inline void renderer_blend_texture(struct RendererCore * ctx, struct CoverageRuns * rle, struct TexturePaint * texture)
{
	if(texture)
	{
		struct RendererState * state = ctx->state;
		struct TextureBlendData data;
		data.width = texture->surface->width;
		data.height = texture->surface->height;
		data.stride = texture->surface->stride;
		data.alpha = (int)(state->opacity * texture->opacity * 256.0);
		data.pixels = texture->surface->pixels;
		data.matrix = texture->matrix;
		renderer_matrix_multiply(&data.matrix, &data.matrix, &state->matrix);
		renderer_matrix_invert(&data.matrix);
		struct AffineMatrix * m = &data.matrix;
		if((m->a == 1.0) && (m->b == 0.0) && (m->c == 0.0) && (m->d == 1.0))
		{
			if(texture->type == RENDERER_TEXTURE_TYPE_PLAIN)
				blend_untransformed_argb(ctx->surface, state->op, rle, &data);
			else
				blend_untransformed_tiled_argb(ctx->surface, state->op, rle, &data);
		}
		else
		{
			if(texture->type == RENDERER_TEXTURE_TYPE_PLAIN)
				blend_transformed_argb(ctx->surface, state->op, rle, &data);
			else
				blend_transformed_tiled_argb(ctx->surface, state->op, rle, &data);
		}
	}
}

static void renderer_blend(struct RendererCore * ctx, struct CoverageRuns * rle)
{
	if(rle && (rle->spans.size > 0))
	{
		struct RenderPaint * source = &ctx->state->paint;
		switch(source->type)
		{
		case RENDERER_PAINT_TYPE_COLOR:
			renderer_blend_color(ctx, rle, &source->color);
			break;
		case RENDERER_PAINT_TYPE_GRADIENT:
			renderer_blend_gradient(ctx, rle, &source->gradient);
			break;
		case RENDERER_PAINT_TYPE_TEXTURE:
			renderer_blend_texture(ctx, rle, &source->texture);
		default:
			break;
		}
	}
}

static struct RendererState * renderer_state_create(void)
{
	struct RendererState * state = static_cast<struct RendererState *>(rendererAllocate(sizeof(struct RendererState)));
	if(!state)
		return NULL;
	state->clippath = NULL;
	renderer_paint_init(&state->paint);
	renderer_matrix_init_identity(&state->matrix);
	state->winding = RENDERER_FILL_RULE_NON_ZERO;
	state->stroke.width = 1.0;
	state->stroke.miterlimit = 10.0;
	state->stroke.cap = RENDERER_LINE_CAP_BUTT;
	state->stroke.join = RENDERER_LINE_JOIN_MITER;
	state->stroke.dash = NULL;
	state->op = RENDERER_OPERATOR_SRC_OVER;
	state->opacity = 1.0;
	state->next = NULL;
	return state;
}

static struct RendererState * renderer_state_clone(struct RendererState * state)
{
	if(!state)
		return NULL;
	struct RendererState * newstate = renderer_state_create();
	if(!newstate)
		return NULL;
	newstate->clippath = renderer_rle_clone(state->clippath);
	renderer_paint_copy(&newstate->paint, &state->paint);
	newstate->matrix = state->matrix;
	newstate->winding = state->winding;
	newstate->stroke.width = state->stroke.width;
	newstate->stroke.miterlimit = state->stroke.miterlimit;
	newstate->stroke.cap = state->stroke.cap;
	newstate->stroke.join = state->stroke.join;
	newstate->stroke.dash = renderer_dash_clone(state->stroke.dash);
	newstate->op = state->op;
	newstate->opacity = state->opacity;
	newstate->next = NULL;
	return newstate;
}

static void renderer_state_destroy(struct RendererState * state)
{
	renderer_rle_destroy(state->clippath);
	renderer_paint_destroy(&state->paint);
	renderer_dash_destroy(state->stroke.dash);
	rendererDeallocate(state);
}

struct RendererCore * renderer_create(struct SurfaceStorage * surface)
{
	if(!surface)
		return NULL;
	struct RendererCore * ctx = static_cast<struct RendererCore *>(rendererAllocate(sizeof(struct RendererCore)));
	if(!ctx)
		return NULL;
	memset(ctx, 0, sizeof(*ctx));
	ctx->surface = renderer_surface_reference(surface);
	ctx->state = renderer_state_create();
	ctx->path = renderer_path_create();
	ctx->rle = renderer_rle_create();
	ctx->clippath = NULL;
	ctx->clip.x = 0.0;
	ctx->clip.y = 0.0;
	ctx->clip.w = surface->width;
	ctx->clip.h = surface->height;
	ctx->outline_data = NULL;
	ctx->outline_size = 0;
	if(!ctx->surface || !ctx->state || !ctx->path || !ctx->rle)
	{
		renderer_destroy(ctx);
		return NULL;
	}
	return ctx;
}

void renderer_destroy(struct RendererCore * ctx)
{
	if(ctx)
	{
		while(ctx->state)
		{
			struct RendererState * state = ctx->state;
			ctx->state = state->next;
			renderer_state_destroy(state);
		}
		renderer_surface_destroy(ctx->surface);
		renderer_path_destroy(ctx->path);
		renderer_rle_destroy(ctx->rle);
		renderer_rle_destroy(ctx->clippath);
		if(ctx->outline_data)
			rendererDeallocate(ctx->outline_data);
		rendererDeallocate(ctx);
	}
}

void renderer_save(struct RendererCore * ctx)
{
	if(!ctx || !ctx->state)
		return;
	struct RendererState * state = renderer_state_clone(ctx->state);
	if(!state)
		return;
	state->next = ctx->state;
	ctx->state = state;
}

void renderer_restore(struct RendererCore * ctx)
{
	if(!ctx || !ctx->state || !ctx->state->next)
		return;
	struct RendererState * state = ctx->state;
	ctx->state = state->next;
	renderer_state_destroy(state);
}

struct RenderColor * renderer_set_source_rgb(struct RendererCore * ctx, double r, double g, double b)
{
	return renderer_set_source_rgba(ctx, r, g, b, 1.0);
}

struct RenderColor * renderer_set_source_rgba(struct RendererCore * ctx, double r, double g, double b, double a)
{
	struct RenderPaint * paint = &ctx->state->paint;
	paint->type = RENDERER_PAINT_TYPE_COLOR;
	renderer_color_init_rgba(&paint->color, r, g, b, a);
	return &paint->color;
}

struct RenderColor * renderer_set_source_color(struct RendererCore * ctx, struct RenderColor * color)
{
	return renderer_set_source_rgba(ctx, color->r, color->g, color->b, color->a);
}

struct GradientPaint * renderer_set_source_linear_gradient(struct RendererCore * ctx, double x1, double y1, double x2, double y2)
{
	struct RenderPaint * paint = &ctx->state->paint;
	paint->type = RENDERER_PAINT_TYPE_GRADIENT;
	renderer_gradient_init_linear(&paint->gradient, x1, y1, x2, y2);
	return &paint->gradient;
}

struct GradientPaint * renderer_set_source_radial_gradient(struct RendererCore * ctx, double cx, double cy, double cr, double fx, double fy, double fr)
{
	struct RenderPaint * paint = &ctx->state->paint;
	paint->type = RENDERER_PAINT_TYPE_GRADIENT;
	renderer_gradient_init_radial(&paint->gradient, cx, cy, cr, fx, fy, fr);
	return &paint->gradient;
}

static inline struct TexturePaint * renderer_set_texture(struct RendererCore *ctx, struct SurfaceStorage * surface, enum TextureTiling type)
{
	struct RenderPaint * paint = &ctx->state->paint;
	paint->type = RENDERER_PAINT_TYPE_TEXTURE;
	renderer_texture_init(&paint->texture, surface, type);
	return &paint->texture;
}

struct TexturePaint * renderer_set_source_surface(struct RendererCore * ctx, struct SurfaceStorage * surface, double x, double y)
{
	struct TexturePaint * texture = renderer_set_texture(ctx, surface, RENDERER_TEXTURE_TYPE_PLAIN);
	renderer_matrix_init_translate(&texture->matrix, x, y);
	return texture;
}

void renderer_set_operator(struct RendererCore * ctx, enum BlendOperator op)
{
	ctx->state->op = op;
}

void renderer_set_opacity(struct RendererCore * ctx, double opacity)
{
	ctx->state->opacity = clampValue(opacity, 0.0, 1.0);
}

void renderer_set_fill_rule(struct RendererCore * ctx, enum WindingRule winding)
{
	ctx->state->winding = winding;
}

void renderer_set_line_width(struct RendererCore * ctx, double width)
{
	ctx->state->stroke.width = width;
}

void renderer_set_line_cap(struct RendererCore * ctx, enum StrokeCap cap)
{
	ctx->state->stroke.cap = cap;
}

void renderer_set_line_join(struct RendererCore * ctx, enum StrokeJoin join)
{
	ctx->state->stroke.join = join;
}

void renderer_set_miter_limit(struct RendererCore * ctx, double limit)
{
	ctx->state->stroke.miterlimit = limit;
}

void renderer_set_dash(struct RendererCore * ctx, double * dashes, int ndash, double offset)
{
	renderer_dash_destroy(ctx->state->stroke.dash);
	ctx->state->stroke.dash = renderer_dash_create(dashes, ndash, offset);
}

void renderer_translate(struct RendererCore * ctx, double tx, double ty)
{
	renderer_matrix_translate(&ctx->state->matrix, tx, ty);
}

void renderer_scale(struct RendererCore * ctx, double sx, double sy)
{
	renderer_matrix_scale(&ctx->state->matrix, sx, sy);
}

void renderer_rotate(struct RendererCore * ctx, double r)
{
	renderer_matrix_rotate(&ctx->state->matrix, r);
}

void renderer_transform(struct RendererCore * ctx, struct AffineMatrix * m)
{
	renderer_matrix_multiply(&ctx->state->matrix, m, &ctx->state->matrix);
}

void renderer_set_matrix(struct RendererCore * ctx, struct AffineMatrix * m)
{
	memcpy(&ctx->state->matrix, m, sizeof(struct AffineMatrix));
}

void renderer_identity_matrix(struct RendererCore * ctx)
{
	renderer_matrix_init_identity(&ctx->state->matrix);
}

void renderer_move_to(struct RendererCore * ctx, double x, double y)
{
	renderer_path_move_to(ctx->path, x, y);
}

void renderer_line_to(struct RendererCore * ctx, double x, double y)
{
	renderer_path_line_to(ctx->path, x, y);
}

void renderer_curve_to(struct RendererCore * ctx, double x1, double y1, double x2, double y2, double x3, double y3)
{
	renderer_path_curve_to(ctx->path, x1, y1, x2, y2, x3, y3);
}

void renderer_quad_to(struct RendererCore * ctx, double x1, double y1, double x2, double y2)
{
	renderer_path_quad_to(ctx->path, x1, y1, x2, y2);
}

void renderer_rel_move_to(struct RendererCore * ctx, double dx, double dy)
{
	renderer_path_rel_move_to(ctx->path, dx, dy);
}

void renderer_rel_line_to(struct RendererCore * ctx, double dx, double dy)
{
	renderer_path_rel_line_to(ctx->path, dx, dy);
}

void renderer_rel_curve_to(struct RendererCore * ctx, double dx1, double dy1, double dx2, double dy2, double dx3, double dy3)
{
	renderer_path_rel_curve_to(ctx->path, dx1, dy1, dx2, dy2, dx3, dy3);
}

void renderer_rel_quad_to(struct RendererCore * ctx, double dx1, double dy1, double dx2, double dy2)
{
	renderer_path_rel_quad_to(ctx->path, dx1, dy1, dx2, dy2);
}

void renderer_rectangle(struct RendererCore * ctx, double x, double y, double w, double h)
{
	renderer_path_add_rectangle(ctx->path, x, y, w, h);
}

void renderer_round_rectangle(struct RendererCore * ctx, double x, double y, double w, double h, double rx, double ry)
{
	renderer_path_add_round_rectangle(ctx->path, x, y, w, h, rx, ry);
}

void renderer_ellipse(struct RendererCore * ctx, double cx, double cy, double rx, double ry)
{
	renderer_path_add_ellipse(ctx->path, cx, cy, rx, ry);
}

void renderer_circle(struct RendererCore * ctx, double cx, double cy, double r)
{
	renderer_path_add_ellipse(ctx->path, cx, cy, r, r);
}

void renderer_arc(struct RendererCore * ctx, double cx, double cy, double r, double a0, double a1)
{
	renderer_path_add_arc(ctx->path, cx, cy, r, a0, a1, 0);
}

void renderer_arc_negative(struct RendererCore * ctx, double cx, double cy, double r, double a0, double a1)
{
	renderer_path_add_arc(ctx->path, cx, cy, r, a0, a1, 1);
}

void renderer_new_path(struct RendererCore * ctx)
{
	renderer_path_clear(ctx->path);
}

void renderer_close_path(struct RendererCore * ctx)
{
	renderer_path_close(ctx->path);
}

void renderer_reset_clip(struct RendererCore * ctx)
{
	renderer_rle_destroy(ctx->state->clippath);
	ctx->state->clippath = NULL;
}

void renderer_clip(struct RendererCore * ctx)
{
	renderer_clip_preserve(ctx);
	renderer_new_path(ctx);
}

void renderer_clip_preserve(struct RendererCore * ctx)
{
	struct RendererState * state = ctx->state;
	if(state->clippath)
	{
		renderer_rle_clear(ctx->rle);
		renderer_rle_rasterize(ctx, ctx->rle, ctx->path, &state->matrix, &ctx->clip, NULL, state->winding);
		renderer_rle_clip_path(state->clippath, ctx->rle);
	}
	else
	{
		state->clippath = renderer_rle_create();
		renderer_rle_rasterize(ctx, state->clippath, ctx->path, &state->matrix, &ctx->clip, NULL, state->winding);
	}
}

void renderer_fill(struct RendererCore * ctx)
{
	renderer_fill_preserve(ctx);
	renderer_new_path(ctx);
}

void renderer_fill_preserve(struct RendererCore * ctx)
{
	struct RendererState * state = ctx->state;
	renderer_rle_clear(ctx->rle);
	renderer_rle_rasterize(ctx, ctx->rle, ctx->path, &state->matrix, &ctx->clip, NULL, state->winding);
	renderer_rle_clip_path(ctx->rle, state->clippath);
	renderer_blend(ctx, ctx->rle);
}

void renderer_stroke(struct RendererCore * ctx)
{
	renderer_stroke_preserve(ctx);
	renderer_new_path(ctx);
}

void renderer_stroke_preserve(struct RendererCore * ctx)
{
	struct RendererState * state = ctx->state;
	renderer_rle_clear(ctx->rle);
	renderer_rle_rasterize(ctx, ctx->rle, ctx->path, &state->matrix, &ctx->clip, &state->stroke, RENDERER_FILL_RULE_NON_ZERO);
	renderer_rle_clip_path(ctx->rle, state->clippath);
	renderer_blend(ctx, ctx->rle);
}

void renderer_paint(struct RendererCore * ctx)
{
	struct RendererState * state = ctx->state;
	if((state->clippath == NULL) && (ctx->clippath == NULL))
	{
		struct RenderPath * path = renderer_path_create();
		renderer_path_add_rectangle(path, ctx->clip.x, ctx->clip.y, ctx->clip.w, ctx->clip.h);
		struct AffineMatrix m;
		renderer_matrix_init_identity(&m);
		ctx->clippath = renderer_rle_create();
		renderer_rle_rasterize(ctx, ctx->clippath, path, &m, &ctx->clip, NULL, RENDERER_FILL_RULE_NON_ZERO);
		renderer_path_destroy(path);
	}
	struct CoverageRuns * rle = state->clippath ? state->clippath : ctx->clippath;
	renderer_blend(ctx, rle);
}

}  // namespace stencil::gfx::detail
