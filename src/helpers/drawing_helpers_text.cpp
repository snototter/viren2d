// STL
#include <cmath>
#include <memory>
#include <string>
#include <cstdlib>


// non-STL, external
#include <werkzeugkiste/geometry/utils.h>
namespace wgu = werkzeugkiste::geometry;


// Custom
#include <helpers/drawing_helpers.h>
#include <helpers/enum.h>
#include <helpers/logging.h>

// Flag to enable debugging the text extent (will render an additional box
// around the text and also highlight the given reference position)
//#define VIREN2D_DEBUG_TEXT_EXTENT


namespace viren2d {

Vec2d MeasureText(
    const std::vector<std::string> &text,
    const TextStyle &text_style, const Vec2d &padding) {
  if (text.empty() || !text_style.IsValid()) {
    return {0.0, 0.0};
  }

  // Use the same surface type as the painter for consistent font metrics.
  // Measuring the layout needs a Cairo context but draws no pixels.
  std::unique_ptr<cairo_surface_t, decltype(&cairo_surface_destroy)> surface(
      cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 1, 1),
      cairo_surface_destroy);
  std::unique_ptr<cairo_t, decltype(&cairo_destroy)> context(
      cairo_create(surface.get()), cairo_destroy);

  helpers::ApplyTextStyle(context.get(), text_style, false);
  helpers::MultiLineText layout(text, text_style, context.get());
  if (cairo_status(context.get()) != CAIRO_STATUS_SUCCESS) {
    return {0.0, 0.0};
  }
  layout.Align({0.0, 0.0}, Anchor::TopLeft, padding, {-1.0, -1.0});
  return {layout.Width(), layout.Height()};
}


namespace helpers {
//---------------------------------------------------- Text metrics
SingleLineText::SingleLineText(
    const char *line, cairo_t *context,
    cairo_font_extents_t *font_metrics)
  : text(line),
    reference_point(0.0, 0.0) {
  Init(context, font_metrics);
}


void SingleLineText::Align(
    Vec2d anchor_position, Anchor anchor) {
  // Default Cairo text `position` is bottom-left,
  // indicating the "reference point".

  // Useful resources on text/layout in Cairo:
  // https://www.cairographics.org/tutorial/#L1understandingtext
  // https://www.cairographics.org/tutorial/textextents.c
  // https://www.cairographics.org/samples/text_align_center/

  // Adjust horizontal alignment.
  double x = anchor_position.X();
  if (IsFlagSet(anchor, HorizontalAlignment::Center)) {
    x -= (width / 2.0 + bearing_x);
  } else if (IsFlagSet(anchor, HorizontalAlignment::Right)) {
    x -= (width + bearing_x);
  } else {  // Left-aligned
    x -= bearing_x;
  }

  // Adjust vertical alignment.
  double y = anchor_position.Y();
  if (IsFlagSet(anchor, VerticalAlignment::Center)) {
    y -= (height / 2.0 + bearing_y);
  } else if (IsFlagSet(anchor, VerticalAlignment::Top)) {
    y -= bearing_y;
  } else {  // Bottom-aligned
    y -= (height + bearing_y);
  }

  reference_point = {x, y};
}


void SingleLineText::PlaceText(cairo_t *context) const {
  // Shift to the pixel center, and move to the origin of the
  // first glyph. Then, let Cairo render the text:
  const auto position = reference_point + 0.5;
  cairo_move_to(context, position.X(), position.Y());
  cairo_show_text(context, text);
}


void SingleLineText::Init(
    cairo_t *context, cairo_font_extents_t *font_metrics) {
  // Compute extent:
  //   width: always the actual width
  //   height: either actual height or
  //     font height.
  cairo_text_extents_t text_extent;
  cairo_text_extents(context, text, &text_extent);

  width = std::round(text_extent.width);
  bearing_x = std::round(text_extent.x_bearing);

  if (font_metrics) {
    height = std::round(font_metrics->ascent + font_metrics->descent);
    bearing_y = -std::round(font_metrics->ascent);
  } else {
    height = std::round(text_extent.height);
    bearing_y = std::round(text_extent.y_bearing);
  }
}


MultiLineText::MultiLineText(
    const std::vector<std::string> &text,
    const TextStyle &text_style, cairo_t *context)
  : top_left(0.0, 0.0), padding(0.0, 0.0), fixed_size(0.0, 0.0),
    width(0.0), height(0.0), style(text_style) {
  cairo_font_extents_t font_extent;
  cairo_font_extents(context, &font_extent);

  for (std::size_t idx = 0; idx < text.size(); ++idx) {
    lines.push_back(
          SingleLineText(text[idx].c_str(), context, &font_extent));
    width = std::max(width, lines[idx].Width());

    height += LineHeight(idx);
  }
}


void MultiLineText::Align(
    Vec2d anchor_point, Anchor anchor,
    Vec2d padding, Vec2d fixed_size) {
  // Store padding & fixed size as we need it for the
  // subsequent PlaceText() call.
  this->fixed_size = fixed_size;
  this->padding = padding;

  // Adjust left corner
  if (IsFlagSet(anchor, HorizontalAlignment::Center)) {
    top_left.SetX(anchor_point.X() - Width() / 2.0);
  } else if (IsFlagSet(anchor, HorizontalAlignment::Right)) {
    top_left.SetX(anchor_point.X() - Width());
  } else {  // Left-aligned
    top_left.SetX(anchor_point.X());
  }

  // Adjust top corner
  if (IsFlagSet(anchor, VerticalAlignment::Center)) {
    top_left.SetY(anchor_point.Y() - Height() / 2.0);
  } else if (IsFlagSet(anchor, VerticalAlignment::Top)) {
    top_left.SetY(anchor_point.Y());
  } else {  // Bottom-aligned
    top_left.SetY(anchor_point.Y() - Height());
  }

  // Compute the horizontal anchor coordinate
  // for each TextLine depending on the
  // user's TextStyle choice:
  double x = 0.0;
  switch(style.halign) {
    case HorizontalAlignment::Left:
      x = top_left.X() + padding.X();
      break;

    case HorizontalAlignment::Center:
      x = top_left.X() + Width() / 2.0;
      break;

    case HorizontalAlignment::Right:
      x = top_left.X() + Width() - padding.X();
      break;
  }

  // Compute the vertical anchor coordinate
  double y = 0.0;
  switch(style.valign) {
    case VerticalAlignment::Top:
      y = top_left.Y() + padding.Y();
      break;

    case VerticalAlignment::Bottom:
      y = top_left.Y() + Height() - padding.Y() - height;
      break;

    case VerticalAlignment::Center:
      y = top_left.Y() + (Height() / 2.0) - (height / 2.0);
      break;
  }

  // Align each SingleLineText:
  for (std::size_t idx = 0; idx < lines.size(); ++idx) {
    y += LineHeight(idx);
    lines[idx].Align(
          Vec2d(x, y),
          VerticalAlignment::Bottom | style.halign);
  }
}


Rect MultiLineText::BoundingBox(double corner_radius) const {
  double w = Width();
  double h = Height();
  return Rect(
        top_left.X() + w / 2.0,
        top_left.Y() + h / 2.0,
        w, h, 0.0, corner_radius);
}


void MultiLineText::PlaceText(cairo_t *context) const {
  for (const auto &line : lines) {
    line.PlaceText(context);
  }
}


double MultiLineText::Width() const {
  return (fixed_size.Width() > 0.0)
      ? fixed_size.Width()
      : (width + 2 * padding.X());
}


double MultiLineText::Height() const {
  return (fixed_size.Height() > 0.0)
      ? fixed_size.Height()
      : (height + 2 * padding.Y());
}


double MultiLineText::LineHeight(std::size_t idx) const {
  return (lines[idx].Height() * ((idx == 0) ? 1.0 : style.line_spacing));
}


//---------------------------------------------------- Text (plain & boxed)
Rect DrawText(cairo_surface_t *surface, cairo_t *context,
    const std::vector<std::string> &text,
    const Vec2d &anchor_position, Anchor anchor,
    const TextStyle &text_style, const Vec2d &padding,
    double rotation, const LineStyle &box_line_style,
    const Color &box_fill_color, double box_corner_radius,
    const Vec2d &fixed_box_size) {
  if (!CheckCanvas(surface, context)) {
    return Rect();
  }

  if (text.empty()) {
    return Rect();
  }

  if (!text_style.IsValid()) {
    std::string s("Cannot draw text with invalid style: ");
    s += text_style.ToString();
    s += '!';
    SPDLOG_WARN(s);
    return Rect();
  }

  // Push the current context. Now, we just apply styles
  // specific to *this* DrawText call.
  cairo_save(context);

  // Shift the context to the desired anchor point
  // and rotate.
  cairo_translate(context, anchor_position.X(), anchor_position.Y());
  cairo_rotate(context, wgu::Deg2Rad(rotation));
  const Vec2d transformed_anchor_position{0, 0};

  // Query the rendered text extents and use them to adjust
  // the position according to the desired anchor.
  ApplyTextStyle(context, text_style, false);
  MultiLineText mlt(text, text_style, context);
  mlt.Align(transformed_anchor_position, anchor, padding, fixed_box_size);

#ifdef VIREN2D_DEBUG_TEXT_EXTENT
  // Draw a box showing the text extent
  DrawRect(surface, context, mlt.BoundingBox(),
           LineStyle(1, text_style.font_color), Color::Invalid);

  // Draw a box or circle at the desired location, showing the
  // size of the padded region
  ApplyLineStyle(context, LineStyle(1, Color::Black));
  if (padding.LengthSquared() > 0) {
    cairo_rectangle(
          context,
          transformed_anchor_position.x() - padding.x() + 0.5,
          transformed_anchor_position.y() - padding.y() + 0.5,
          2 * padding.x(), 2 * padding.y());
  } else {
    // If the text is not padded, draw a small circle instead:
    cairo_arc(
          context,
          transformed_anchor_position.x() + 0.5,
          transformed_anchor_position.y() + 0.5,
          4, 0, 2 * M_PI);
  }
  cairo_stroke(context);
#endif  // VIREN2D_DEBUG_TEXT_EXTENT

  // Reuse DrawRect() if we need to draw a text box:
  if (box_fill_color.IsValid() || box_line_style.IsValid()) {
    DrawRect(
          surface, context,
          mlt.BoundingBox(box_corner_radius),
          box_line_style, box_fill_color);
  }

  // Now that the optional text box has been drawn, we
  // have to make sure that we plot the text in the
  // correct color.
  ApplyColor(context, text_style.color);
  mlt.PlaceText(context);

  // Pop the original context.
  cairo_new_path(context);
  cairo_restore(context);
  // Since the text was drawn at a transformed
  // context, we need to adjust its bounding box:
  Rect bounding_box = mlt.BoundingBox();
  bounding_box.rotation = rotation;
  bounding_box.cx = anchor_position.X();
  bounding_box.cy = anchor_position.Y();
  return bounding_box;
}
} // namespace helpers
} // namespace viren2d
