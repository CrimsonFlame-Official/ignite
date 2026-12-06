// Ignite layout implementation.
#include "layout.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace ignite {

namespace {
// Lengths: "12px" -> 12.0, "50%" -> fraction of containing block,
// "2em" -> 2 * font_px (v0: fixed 16px font), "25vh" -> 25% of the
// viewport height, "auto"/"none"/"" -> 0 (callers test "auto" separately).
double parse_length(const std::string& v, double containing, double viewport_h,
                    double font_px = 16.0) {
    if (v.empty() || v == "auto" || v == "none") return 0;
    try {
        if (v.size() > 2 && v.compare(v.size() - 2, 2, "px") == 0)
            return std::stod(v.substr(0, v.size() - 2));
        if (v.size() > 2 && v.compare(v.size() - 2, 2, "em") == 0)
            return std::stod(v.substr(0, v.size() - 2)) * font_px;
        if (v.size() > 2 && v.compare(v.size() - 2, 2, "vh") == 0)
            return std::stod(v.substr(0, v.size() - 2)) * viewport_h / 100.0;
        if (!v.empty() && v.back() == '%')
            return containing * std::stod(v.substr(0, v.size() - 1)) / 100.0;
        return std::stod(v);
    } catch (...) {
        return 0;
    }
}

// Expands "margin"/"padding" shorthands into longhands (CSS 1-4 value form).
// Only fills longhands that are not already set, so an explicit longhand wins.
void expand_box_shorthand(css::ComputedStyle& style, const char* shorthand,
                          const char* top, const char* right, const char* bottom,
                          const char* left) {
    auto it = style.find(shorthand);
    if (it == style.end()) return;
    std::vector<std::string> vals;
    std::string cur;
    for (char c : it->second) {
        if (c == ' ' || c == '\t') {
            if (!cur.empty()) {
                vals.push_back(cur);
                cur.clear();
            }
        } else {
            cur += c;
        }
    }
    if (!cur.empty()) vals.push_back(cur);
    if (vals.empty()) return;
    std::string t, r, b, l;
    if (vals.size() == 1) {
        t = r = b = l = vals[0];
    } else if (vals.size() == 2) {
        t = b = vals[0];
        r = l = vals[1];
    } else if (vals.size() == 3) {
        t = vals[0];
        r = l = vals[1];
        b = vals[2];
    } else {
        t = vals[0];
        r = vals[1];
        b = vals[2];
        l = vals[3];
    }
    if (!style.count(top)) style[top] = t;
    if (!style.count(right)) style[right] = r;
    if (!style.count(bottom)) style[bottom] = b;
    if (!style.count(left)) style[left] = l;
}

// "background: <color>" is the common single-value form; expand it to
// background-color so paint can see it. light-dark(light, dark) resolves to
// the dark value (Spark runs dark).
void expand_background_shorthand(css::ComputedStyle& style) {
    auto it = style.find("background");
    if (it == style.end() || style.count("background-color")) return;
    std::string v = it->second;
    size_t a = v.find_first_not_of(" \t\n\r");
    if (a == std::string::npos) return;
    size_t b = v.find_last_not_of(" \t\n\r");
    v = v.substr(a, b - a + 1);
    // light-dark(light, dark): take the dark value.
    if (v.rfind("light-dark(", 0) == 0) {
        size_t comma = v.find(',');
        size_t close = v.rfind(')');
        if (comma == std::string::npos || close == std::string::npos ||
            close <= comma)
            return;
        v = v.substr(comma + 1, close - comma - 1);
        a = v.find_first_not_of(" \t\n\r");
        if (a == std::string::npos) return;
        b = v.find_last_not_of(" \t\n\r");
        v = v.substr(a, b - a + 1);
    }
    // Only the first token can be the color ("red url(x)" -> "red").
    size_t sp = v.find_first_of(" \t");
    if (sp != std::string::npos) v = v.substr(0, sp);
    if (!v.empty() && (v[0] == '#' || v == "transparent" ||
                       (v[0] >= 'a' && v[0] <= 'z') || (v[0] >= 'A' && v[0] <= 'Z')))
        style["background-color"] = v;
}

// "flex: none|auto|<grow> [<shrink> [<basis>]]" -> flex-grow/-shrink/-basis.
void expand_flex_shorthand(css::ComputedStyle& style) {
    auto it = style.find("flex");
    if (it == style.end()) return;
    std::string v = it->second;
    if (style.count("flex-grow") && style.count("flex-shrink") &&
        style.count("flex-basis"))
        return;
    std::vector<std::string> vals;
    std::string cur;
    for (char c : v) {
        if (c == ' ' || c == '\t') {
            if (!cur.empty()) {
                vals.push_back(cur);
                cur.clear();
            }
        } else {
            cur += c;
        }
    }
    if (!cur.empty()) vals.push_back(cur);
    if (vals.empty()) return;
    auto is_num = [](const std::string& s) {
        if (s.empty()) return false;
        size_t i = (s[0] == '-' || s[0] == '+') ? 1 : 0;
        bool any = false, dot = false;
        for (; i < s.size(); ++i) {
            if (s[i] == '.') {
                if (dot) return false;
                dot = true;
            } else if (s[i] < '0' || s[i] > '9') {
                return false;
            } else {
                any = true;
            }
        }
        return any;
    };
    if (vals[0] == "none") {
        if (!style.count("flex-grow")) style["flex-grow"] = "0";
        if (!style.count("flex-shrink")) style["flex-shrink"] = "0";
        if (!style.count("flex-basis")) style["flex-basis"] = "auto";
        return;
    }
    if (vals[0] == "auto") {
        if (!style.count("flex-grow")) style["flex-grow"] = "1";
        if (!style.count("flex-shrink")) style["flex-shrink"] = "1";
        if (!style.count("flex-basis")) style["flex-basis"] = "auto";
        return;
    }
    if (!is_num(vals[0])) return;
    if (!style.count("flex-grow")) style["flex-grow"] = vals[0];
    if (vals.size() >= 2 && is_num(vals[1])) {
        if (!style.count("flex-shrink")) style["flex-shrink"] = vals[1];
        if (vals.size() >= 3 && !style.count("flex-basis"))
            style["flex-basis"] = vals[2];
        else if (!style.count("flex-basis"))
            style["flex-basis"] = "0%";
    } else if (vals.size() >= 2 && !style.count("flex-basis")) {
        // "flex: <grow> <basis>"
        style["flex-basis"] = vals[1];
        if (!style.count("flex-shrink")) style["flex-shrink"] = "1";
    } else if (!style.count("flex-basis")) {
        if (!style.count("flex-shrink")) style["flex-shrink"] = "1";
        style["flex-basis"] = "0%";
    }
}

// "gap: <row> [<column>]" -> row-gap / column-gap.
void expand_gap_shorthand(css::ComputedStyle& style) {
    auto it = style.find("gap");
    if (it == style.end()) return;
    std::vector<std::string> vals;
    std::string cur;
    for (char c : it->second) {
        if (c == ' ' || c == '\t') {
            if (!cur.empty()) {
                vals.push_back(cur);
                cur.clear();
            }
        } else {
            cur += c;
        }
    }
    if (!cur.empty()) vals.push_back(cur);
    if (vals.empty()) return;
    if (!style.count("row-gap")) style["row-gap"] = vals[0];
    if (!style.count("column-gap"))
        style["column-gap"] = vals.size() >= 2 ? vals[1] : vals[0];
}

bool is_hidden_tag(const std::string& tag) {
    return tag == "head" || tag == "script" || tag == "style" ||
           tag == "meta" || tag == "link" || tag == "title";
}

css::MatchElement to_match(const std::shared_ptr<Node>& node,
                           std::vector<css::MatchElement>& storage) {
    // Build a MatchElement chain up the ancestor axis.
    std::vector<std::shared_ptr<Node>> chain;
    for (auto n = node; n; n = n->parent()) chain.push_back(n);
    storage.clear();
    storage.reserve(chain.size());
    for (int i = static_cast<int>(chain.size()) - 1; i >= 0; --i) {
        css::MatchElement m;
        if (chain[i]->type() == NodeType::Element) {
            auto* el = static_cast<ElementNode*>(chain[i].get());
            m.tag = el->tag_name();
            m.id = el->get_attribute("id");
            std::string cls = el->get_attribute("class");
            size_t p = 0;
            while (p <= cls.size()) {
                size_t q = cls.find(' ', p);
                std::string c = cls.substr(p, q == std::string::npos ? q : q - p);
                if (!c.empty()) m.classes.push_back(c);
                if (q == std::string::npos) break;
                p = q + 1;
            }
        }
        m.parent = storage.empty() ? nullptr : &storage.back();
        storage.push_back(std::move(m));
    }
    return storage.back();
}

// Width of all text under a node (v0 fixed metrics: 8px/char). Used to
// size <button> elements to their label.
double subtree_text_width(const std::shared_ptr<Node>& node) {
    double w = 0;
    if (node->type() == NodeType::Text) {
        auto* t = static_cast<TextNode*>(node.get());
        w += static_cast<double>(t->content().size()) * 8.0;
    }
    for (auto& c : node->children()) w += subtree_text_width(c);
    return w;
}

std::shared_ptr<LayoutNode> convert(const std::shared_ptr<Node>& node,
                                    const std::vector<css::Rule>& rules) {
    if (node->type() == NodeType::Text) {
        auto ln = std::make_shared<LayoutNode>();
        ln->dom_node = node;
        ln->is_block = false;
        return ln;
    }
    if (node->type() != NodeType::Element) {
        // document node: transparent wrapper
        auto ln = std::make_shared<LayoutNode>();
        ln->dom_node = node;
        for (auto& c : node->children()) {
            auto child = convert(c, rules);
            if (child) ln->children.push_back(child);
        }
        return ln;
    }
    auto* el = static_cast<ElementNode*>(node.get());
    if (is_hidden_tag(el->tag_name())) return nullptr;

    std::vector<css::MatchElement> storage;
    css::MatchElement me = to_match(node, storage);
    css::ComputedStyle style = css::cascade(rules, me);
    // Inline style attribute: highest specificity, always wins.
    std::string inline_css = el->get_attribute("style");
    if (!inline_css.empty()) {
        for (auto& d : css::parse_declarations(inline_css))
            style[d.property] = d.value;
    }
    // Expand box shorthands so layout can read the longhands.
    expand_box_shorthand(style, "margin", "margin-top", "margin-right",
                         "margin-bottom", "margin-left");
    expand_box_shorthand(style, "padding", "padding-top", "padding-right",
                         "padding-bottom", "padding-left");
    expand_background_shorthand(style);
    expand_flex_shorthand(style);
    expand_gap_shorthand(style);
    // Replaced elements: size from attributes when CSS gives no size.
    if (el->tag_name() == "img") {
        if (!style.count("width")) {
            std::string w = el->get_attribute("width");
            if (!w.empty()) style["width"] = w + "px";
        }
        if (!style.count("height")) {
            std::string h = el->get_attribute("height");
            if (!h.empty()) style["height"] = h + "px";
        }
    } else if (el->tag_name() == "input") {
        if (!style.count("width")) {
            std::string sz = el->get_attribute("size");
            double chars = 20;
            if (!sz.empty()) {
                try {
                    chars = std::stod(sz);
                } catch (...) {
                }
            }
            char buf[32];
            std::snprintf(buf, sizeof(buf), "%.0fpx", chars * 8.0 + 8.0);
            style["width"] = buf;
        }
    } else if (el->tag_name() == "button") {
        if (!style.count("width")) {
            char buf[32];
            std::snprintf(buf, sizeof(buf), "%.0fpx",
                          subtree_text_width(node) + 16.0);
            style["width"] = buf;
        }
    }

    auto disp = style.find("display");
    if (disp != style.end() && disp->second == "none") return nullptr;

    auto ln = std::make_shared<LayoutNode>();
    ln->dom_node = node;
    ln->style = std::move(style);
    ln->is_block = true;
    auto it = ln->style.find("display");
    if (it != ln->style.end() && (it->second == "inline" || it->second == "inline-block"))
        ln->is_block = false;
    for (auto& c : node->children()) {
        auto child = convert(c, rules);
        if (child) ln->children.push_back(child);
    }
    return ln;
}

// ---- layout helpers ----

std::string style_str(const std::shared_ptr<LayoutNode>& n, const char* prop) {
    auto it = n->style.find(prop);
    return it == n->style.end() ? "" : it->second;
}

double style_num(const std::shared_ptr<LayoutNode>& n, const char* prop,
                 double def) {
    std::string v = style_str(n, prop);
    if (v.empty()) return def;
    try {
        return std::stod(v);
    } catch (...) {
        return def;
    }
}

bool is_flex_container(const std::shared_ptr<LayoutNode>& n) {
    std::string d = style_str(n, "display");
    return d == "flex" || d == "inline-flex";
}

bool is_whitespace_only(const std::string& s) {
    for (char c : s) {
        if (c != ' ' && c != '\t' && c != '\n' && c != '\r') return false;
    }
    return true;
}

bool is_text_node(const std::shared_ptr<LayoutNode>& n) {
    return n->dom_node && n->dom_node->type() == NodeType::Text;
}

// Longest line segment of a text run, in px (v0 fixed metrics: 8px/char).
double estimate_text_width(const std::string& s) {
    double best = 0;
    size_t start = 0;
    while (true) {
        size_t nl = s.find('\n', start);
        size_t len = (nl == std::string::npos) ? s.size() - start : nl - start;
        best = std::max(best, static_cast<double>(len) * 8.0);
        if (nl == std::string::npos) break;
        start = nl + 1;
    }
    return best;
}

int estimate_text_lines(const std::string& s, double width) {
    int lines = 0;
    size_t seg_start = 0;
    while (true) {
        size_t nl = s.find('\n', seg_start);
        size_t seg_len = (nl == std::string::npos) ? s.size() - seg_start
                                                   : nl - seg_start;
        if (seg_start >= s.size() && lines > 0) break;
        double seg_w = static_cast<double>(seg_len) * 8.0;
        int seg_lines =
            std::max(1, (int)std::ceil(seg_w / std::max(1.0, width)));
        lines += seg_lines;
        if (nl == std::string::npos) break;
        seg_start = nl + 1;
    }
    return std::max(1, lines);
}

// Forward declarations.
void pass1(const std::shared_ptr<LayoutNode>& n, double containing_w,
           double cursor_y, double viewport_h);
double layout_children(const std::shared_ptr<LayoutNode>& n, double viewport_h);
void shift_subtree_y(const std::shared_ptr<LayoutNode>& n, double dy);

// Content-based main size of a node (max-content width for a row axis,
// content height for a column axis). Used for flex base sizes.
double estimate_content_main(const std::shared_ptr<LayoutNode>& n, bool is_row,
                             double containing, double viewport_h) {
    if (is_text_node(n)) {
        auto* t = static_cast<TextNode*>(n->dom_node.get());
        if (is_row) return estimate_text_width(t->content());
        return estimate_text_lines(t->content(), containing) * 16.0;
    }
    if (n->dom_node && n->dom_node->type() == NodeType::Element) {
        auto* el = static_cast<ElementNode*>(n->dom_node.get());
        std::string tag = el->tag_name();
        // An explicit main size is the size (callers may check it first,
        // but the recursive estimates need it too).
        std::string ms = style_str(n, is_row ? "width" : "height");
        if (!ms.empty() && ms != "auto") {
            if (tag != "img" && tag != "input" && tag != "button")
                return parse_length(ms, containing, viewport_h);
        }
        if (tag == "img") {
            if (is_row) {
                std::string w = el->get_attribute("width");
                if (!w.empty()) {
                    try {
                        return std::stod(w);
                    } catch (...) {
                    }
                }
                std::string cw = style_str(n, "width");
                if (!cw.empty() && cw != "auto")
                    return parse_length(cw, containing, viewport_h);
                return 300; // HTML default replaced-element width
            }
            std::string h = el->get_attribute("height");
            if (!h.empty()) {
                try {
                    return std::stod(h);
                } catch (...) {
                }
            }
            std::string ch = style_str(n, "height");
            if (!ch.empty() && ch != "auto")
                return parse_length(ch, containing, viewport_h);
            return 150; // HTML default replaced-element height
        }
        if (tag == "input") {
            if (is_row) {
                std::string cw = style_str(n, "width");
                if (!cw.empty() && cw != "auto")
                    return parse_length(cw, containing, viewport_h);
                std::string sz = el->get_attribute("size");
                double chars = 20;
                if (!sz.empty()) {
                    try {
                        chars = std::stod(sz);
                    } catch (...) {
                    }
                }
                return chars * 8.0 + 8.0;
            }
            return 24;
        }
        if (tag == "button") {
            if (is_row) {
                std::string cw = style_str(n, "width");
                if (!cw.empty() && cw != "auto")
                    return parse_length(cw, containing, viewport_h);
                double w = 16.0;
                for (auto& c : n->children)
                    w += estimate_content_main(c, true, containing, viewport_h);
                return w;
            }
            return 28;
        }
    }
    // Generic element: flex containers sum along their main axis and take
    // the max on the cross axis; blocks take the max child width (row) or
    // the sum of child heights (column). Whitespace-only text is not a
    // flex item, so it contributes nothing to a flex estimate.
    if (is_flex_container(n)) {
        std::string dir = style_str(n, "flex-direction");
        bool container_is_row = dir != "column" && dir != "column-reverse";
        bool along_main = (is_row == container_is_row);
        double total = 0;
        int count = 0;
        for (auto& c : n->children) {
            if (is_text_node(c)) {
                auto* t = static_cast<TextNode*>(c->dom_node.get());
                if (is_whitespace_only(t->content())) continue;
            }
            double v = estimate_content_main(c, is_row, containing, viewport_h);
            if (along_main)
                total += v;
            else
                total = std::max(total, v);
            count++;
        }
        if (along_main && count > 1) {
            std::string g = style_str(
                n, container_is_row ? "column-gap" : "row-gap");
            if (!g.empty())
                total += parse_length(g, containing, viewport_h) * (count - 1);
        }
        return total;
    }
    double total = 0;
    for (auto& c : n->children) {
        double v = estimate_content_main(c, is_row, containing, viewport_h);
        if (is_row)
            total = std::max(total, v);
        else
            total += v;
    }
    return total;
}

// Resolve a node's own box (margins, padding, border, content width) from
// its style. Sets content_w but NOT x/y/content_h.
void resolve_box(const std::shared_ptr<LayoutNode>& n, double containing_w,
                 double viewport_h) {
    auto& b = n->box;
    std::string ml_s = style_str(n, "margin-left"),
                mr_s = style_str(n, "margin-right");
    bool ml_auto = ml_s == "auto", mr_auto = mr_s == "auto";
    b.margin_l = ml_auto ? 0 : parse_length(ml_s, containing_w, viewport_h);
    b.margin_r = mr_auto ? 0 : parse_length(mr_s, containing_w, viewport_h);
    b.pad_l = parse_length(style_str(n, "padding-left"), containing_w, viewport_h);
    b.pad_r = parse_length(style_str(n, "padding-right"), containing_w, viewport_h);
    b.pad_t = parse_length(style_str(n, "padding-top"), containing_w, viewport_h);
    b.pad_b = parse_length(style_str(n, "padding-bottom"), containing_w, viewport_h);
    b.border_l = parse_length(style_str(n, "border-left-width"), containing_w, viewport_h);
    b.border_r = parse_length(style_str(n, "border-right-width"), containing_w, viewport_h);
    b.border_t = parse_length(style_str(n, "border-top-width"), containing_w, viewport_h);
    b.border_b = parse_length(style_str(n, "border-bottom-width"), containing_w, viewport_h);

    double avail = containing_w - b.margin_l - b.margin_r;
    std::string w = style_str(n, "width");
    std::string mw = style_str(n, "max-width");
    if (!w.empty() && w != "auto") {
        b.content_w = parse_length(w, containing_w, viewport_h);
    } else {
        b.content_w = avail - b.pad_l - b.pad_r - b.border_l - b.border_r;
        if (!mw.empty() && mw != "none") {
            double m = parse_length(mw, containing_w, viewport_h);
            if (b.content_w > m) b.content_w = m;
        }
    }
    if (b.content_w < 0) b.content_w = 0;

    // "auto" side margins split the leftover space (block centering).
    if (ml_auto || mr_auto) {
        double used = b.content_w + b.pad_l + b.pad_r + b.border_l + b.border_r;
        double leftover = containing_w - used;
        if (leftover < 0) leftover = 0;
        if (ml_auto && mr_auto) b.margin_l = b.margin_r = leftover / 2;
        else if (ml_auto) b.margin_l = leftover;
        else b.margin_r = leftover;
    }
}

// Add dy to a node's y and every descendant's y (y is absolute in this
// layout; x is relative and accumulates in paint, so it needs no shift).
void shift_subtree_y(const std::shared_ptr<LayoutNode>& n, double dy) {
    n->box.y += dy;
    for (auto& c : n->children) shift_subtree_y(c, dy);
}

// Block child layout: stack children vertically. Returns the content height.
double layout_block_children(const std::shared_ptr<LayoutNode>& n,
                             double viewport_h) {
    auto& b = n->box;
    double child_y = b.y + b.border_t + b.pad_t;
    double child_w = b.content_w;
    for (auto& c : n->children) {
        if (is_text_node(c)) {
            auto* t = static_cast<TextNode*>(c->dom_node.get());
            int lines = estimate_text_lines(t->content(), child_w);
            c->box.content_w = child_w;
            c->box.content_h = lines * 16.0;
            c->box.x = 0;
            c->box.y = child_y;
            child_y += c->box.content_h;
            continue;
        }
        pass1(c, child_w, child_y, viewport_h);
        child_y = c->box.y + c->box.border_box_h() +
                  parse_length(style_str(c, "margin-bottom"), child_w, viewport_h);
    }
    return child_y - (b.y + b.border_t + b.pad_t);
}

// Flexbox (single line, no wrap): lay out a flex container's children.
// Returns the container's content height.
double layout_flex_children(const std::shared_ptr<LayoutNode>& n,
                            double viewport_h) {
    auto& b = n->box;
    std::string dir = style_str(n, "flex-direction");
    bool is_row = dir != "column" && dir != "column-reverse";
    bool reverse = dir == "row-reverse" || dir == "column-reverse";
    double gap_main = parse_length(
        style_str(n, is_row ? "column-gap" : "row-gap"), b.content_w, viewport_h);
    // Column containers: the main size is the explicit height if set; with
    // auto height it is the sum of the items (free space is zero).
    double content_main = is_row ? b.content_w : 0;
    bool container_main_known = is_row;
    if (!is_row) {
        std::string h = style_str(n, "height");
        if (!h.empty() && h != "auto") {
            content_main = parse_length(h, b.content_w, viewport_h);
            container_main_known = true;
        }
    }
    double content_cross = is_row ? 0 : b.content_w;
    double origin_main = is_row ? 0 : (b.y + b.border_t + b.pad_t);
    // For a row container the cross origin is the absolute content top;
    // for a column container the cross origin is x=0 (relative).
    double origin_cross = is_row ? (b.y + b.border_t + b.pad_t) : 0;

    struct Item {
        std::shared_ptr<LayoutNode> node;
        bool is_text = false;
        double grow = 0, shrink = 1;
        double base = 0, main = 0, cross = 0;
        double margin_main = 0, margin_cross = 0;
        double pad_main = 0, pad_cross = 0, border_main = 0, border_cross = 0;
        std::string align;
        double outer_main() const {
            return main + pad_main + border_main + margin_main;
        }
        double outer_cross() const {
            return cross + pad_cross + border_cross + margin_cross;
        }
    };
    std::vector<Item> items;
    for (auto& c : n->children) {
        // Whitespace-only text between flex items generates no flex item.
        if (is_text_node(c)) {
            auto* t = static_cast<TextNode*>(c->dom_node.get());
            if (is_whitespace_only(t->content())) continue;
        }
        Item it;
        it.node = c;
        it.is_text = is_text_node(c);
        it.grow = style_num(c, "flex-grow", 0);
        it.shrink = style_num(c, "flex-shrink", 1);
        std::string as = style_str(c, "align-self");
        it.align = (as.empty() || as == "auto") ? style_str(n, "align-items")
                                                 : as;
        if (it.align.empty()) it.align = "stretch";
        if (!it.is_text) {
            resolve_box(c, b.content_w, viewport_h);
            auto& cb = c->box;
            if (is_row) {
                it.margin_main = cb.margin_l + cb.margin_r;
                it.margin_cross = parse_length(style_str(c, "margin-top"),
                                               b.content_w, viewport_h) +
                                  parse_length(style_str(c, "margin-bottom"),
                                               b.content_w, viewport_h);
                it.pad_main = cb.pad_l + cb.pad_r;
                it.pad_cross = cb.pad_t + cb.pad_b;
                it.border_main = cb.border_l + cb.border_r;
                it.border_cross = cb.border_t + cb.border_b;
            } else {
                it.margin_main = parse_length(style_str(c, "margin-top"),
                                              b.content_w, viewport_h) +
                                 parse_length(style_str(c, "margin-bottom"),
                                              b.content_w, viewport_h);
                it.margin_cross = cb.margin_l + cb.margin_r;
                it.pad_main = cb.pad_t + cb.pad_b;
                it.pad_cross = cb.pad_l + cb.pad_r;
                it.border_main = cb.border_t + cb.border_b;
                it.border_cross = cb.border_l + cb.border_r;
            }
        }
        // Flex base size: flex-basis wins, then an explicit main size,
        // then the content size. A % basis/size is meaningless while the
        // container's main size is unknown (auto-height column), so it
        // falls back to the content size.
        std::string basis = style_str(c, "flex-basis");
        auto pct_without_known = [&](const std::string& v) {
            return !container_main_known && !v.empty() && v.back() == '%';
        };
        if (!basis.empty() && basis != "auto" && !pct_without_known(basis)) {
            it.base = parse_length(basis, content_main, viewport_h);
        } else {
            std::string ms = style_str(c, is_row ? "width" : "height");
            if (!ms.empty() && ms != "auto" && !pct_without_known(ms)) {
                it.base = parse_length(ms, content_main, viewport_h);
            } else {
                it.base = estimate_content_main(c, is_row, b.content_w, viewport_h);
            }
        }
        // min-width / min-height clamp the base.
        std::string mn = style_str(c, is_row ? "min-width" : "min-height");
        if (!mn.empty() && mn != "auto" && mn != "none")
            it.base = std::max(it.base, parse_length(mn, content_main, viewport_h));
        it.main = it.base;
        items.push_back(std::move(it));
    }
    int count = static_cast<int>(items.size());
    if (count == 0) return 0;

    // Resolve flexible lengths.
    double total_outer = 0;
    for (auto& it : items) total_outer += it.outer_main();
    if (count > 1) total_outer += gap_main * (count - 1);
    // Auto-height column: the container is exactly as tall as its items,
    // so there is no free space to grow or shrink into.
    if (!is_row && !container_main_known) content_main = total_outer;
    double free = content_main - total_outer;
    if (free > 0) {
        double tg = 0;
        for (auto& it : items) tg += it.grow;
        if (tg > 0) {
            for (auto& it : items)
                it.main = it.base + free * (it.grow / tg);
        }
    } else if (free < 0) {
        double tw = 0;
        for (auto& it : items) tw += it.shrink * it.base;
        if (tw > 0) {
            for (auto& it : items) {
                it.main = it.base + free * (it.shrink * it.base / tw);
                std::string mn =
                    style_str(it.node, is_row ? "min-width" : "min-height");
                double minv = 0;
                if (!mn.empty() && mn != "auto" && mn != "none")
                    minv = parse_length(mn, content_main, viewport_h);
                if (it.main < minv) it.main = minv;
                if (it.main < 0) it.main = 0;
            }
        }
    }
    // Recompute the total with resolved mains.
    total_outer = 0;
    for (auto& it : items) total_outer += it.outer_main();
    if (count > 1) total_outer += gap_main * (count - 1);
    free = content_main - total_outer;

    // Lay out each item's children to measure its cross size.
    for (auto& it : items) {
        auto& cb = it.node->box;
        if (is_row) {
            cb.content_w = it.main;
            cb.x = 0;
            cb.y = origin_cross;
            // Dispatch (not just block): the item may itself be a flex
            // container whose children are flex items.
            it.cross = layout_children(it.node, viewport_h);
            // Replaced elements have an intrinsic/default height even
            // with no children (img: height attr, input: 24, button: 28).
            if (!it.is_text && it.node->dom_node &&
                it.node->dom_node->type() == NodeType::Element) {
                std::string tag =
                    static_cast<ElementNode*>(it.node->dom_node.get())
                        ->tag_name();
                if (tag == "img" || tag == "input" || tag == "button") {
                    double ih = estimate_content_main(it.node, false,
                                                      b.content_w, viewport_h);
                    if (ih > it.cross) it.cross = ih;
                }
            }
            cb.content_h = it.cross;
        } else {
            cb.content_h = it.main;
            cb.y = 0; // final y set below; children lay out relative to 0
            cb.x = 0;
            // Cross size: explicit width, replaced-element width, or content.
            std::string cw = style_str(it.node, "width");
            if (!cw.empty() && cw != "auto") {
                it.cross = parse_length(cw, b.content_w, viewport_h);
            } else if (it.is_text) {
                it.cross = estimate_text_width(
                    static_cast<TextNode*>(it.node->dom_node.get())->content());
            } else {
                it.cross = estimate_content_main(it.node, true, b.content_w,
                                                 viewport_h);
            }
            if (it.align == "stretch") it.cross = b.content_w;
            cb.content_w = it.cross;
            layout_children(it.node, viewport_h);
        }
    }

    // Container cross size (row: tallest item, or the explicit height;
    // column: already known).
    double container_cross = content_cross;
    if (is_row) {
        container_cross = 0;
        for (auto& it : items)
            container_cross = std::max(container_cross, it.outer_cross());
        std::string ch = style_str(n, "height");
        if (!ch.empty() && ch != "auto") {
            double eh = parse_length(ch, b.content_w, viewport_h) - b.pad_t -
                        b.pad_b - b.border_t - b.border_b;
            if (eh > container_cross) container_cross = eh;
        }
    }
    // Stretch: grow the item's cross size to the container's.
    if (is_row) {
        for (auto& it : items) {
            if (it.align == "stretch") {
                it.cross = container_cross - it.pad_cross - it.border_cross -
                           it.margin_cross;
                if (it.cross < 0) it.cross = 0;
                it.node->box.content_h = it.cross;
            }
        }
    }

    // Justify-content: start offset and extra spacing between items.
    std::string justify = style_str(n, "justify-content");
    double start = 0, extra_gap = 0;
    if (justify == "flex-end") start = free > 0 ? free : 0;
    else if (justify == "center") start = free > 0 ? free / 2 : 0;
    else if (justify == "space-between" && count > 1)
        extra_gap = free > 0 ? free / (count - 1) : 0;
    else if (justify == "space-around" && count > 0) {
        extra_gap = free > 0 ? free / count : 0;
        start = extra_gap / 2;
    } else if (justify == "space-evenly" && count > 0) {
        extra_gap = free > 0 ? free / (count + 1) : 0;
        start = extra_gap;
    }

    // Position items.
    double cursor = start;
    for (int i = 0; i < count; ++i) {
        int idx = reverse ? count - 1 - i : i;
        Item& it = items[idx];
        auto& cb = it.node->box;
        // Cross offset.
        double cross_off = 0;
        if (it.align == "flex-end")
            cross_off = container_cross - it.outer_cross();
        else if (it.align == "center")
            cross_off = (container_cross - it.outer_cross()) / 2;
        if (is_row) {
            // x is relative to the container content box; y is absolute.
            cb.x = cursor + (it.is_text ? 0 : cb.margin_l);
            double final_y = origin_cross + cross_off +
                             (it.is_text ? 0 : parse_length(style_str(it.node, "margin-top"),
                                                            b.content_w, viewport_h));
            shift_subtree_y(it.node, final_y - cb.y);
            cb.y = final_y;
        } else {
            // y is the main axis here: the border box starts after the top
            // margin. Children were laid out with y=0, so shift them.
            double mt = it.is_text
                            ? 0
                            : parse_length(style_str(it.node, "margin-top"),
                                           b.content_w, viewport_h);
            cb.y = origin_main + cursor + mt;
            cb.x = cross_off + (it.is_text ? 0 : cb.margin_l);
            for (auto& ch : it.node->children) shift_subtree_y(ch, cb.y);
        }
        cursor += it.outer_main() + gap_main + extra_gap;
    }

    if (is_row) return container_cross;
    return total_outer;
}

double layout_children(const std::shared_ptr<LayoutNode>& n, double viewport_h) {
    if (is_flex_container(n)) return layout_flex_children(n, viewport_h);
    return layout_block_children(n, viewport_h);
}

// Pass 1: top-down. Resolve the box, set x/y, lay out children.
void pass1(const std::shared_ptr<LayoutNode>& n, double containing_w, double cursor_y,
           double viewport_h) {
    resolve_box(n, containing_w, viewport_h);
    n->box.x = n->box.margin_l;
    n->box.y = cursor_y + parse_length(style_str(n, "margin-top"), containing_w,
                                       viewport_h);
    n->box.content_h = layout_children(n, viewport_h);
}

// Pass 2: bottom-up. Explicit heights win; otherwise use accumulated children.
void pass2(const std::shared_ptr<LayoutNode>& n, double containing_w,
           double viewport_h) {
    for (auto& c : n->children) {
        if (c->dom_node && c->dom_node->type() == NodeType::Text) continue;
        pass2(c, n->box.content_w, viewport_h);
    }
    auto it = n->style.find("height");
    if (it != n->style.end() && !it->second.empty() && it->second != "auto") {
        n->box.content_h = parse_length(it->second, containing_w, viewport_h);
    }
    // else keep pass-1 provisional height from children
    auto& b = n->box;
    b.pad_t = b.pad_b = 0;
    auto get = [&](const char* prop) {
        auto it2 = n->style.find(prop);
        return it2 == n->style.end() ? "" : it2->second;
    };
    b.pad_t = parse_length(get("padding-top"), containing_w, viewport_h);
    b.pad_b = parse_length(get("padding-bottom"), containing_w, viewport_h);
    b.border_t = parse_length(get("border-top-width"), containing_w, viewport_h);
    b.border_b = parse_length(get("border-bottom-width"), containing_w, viewport_h);
}
} // namespace

std::shared_ptr<LayoutNode> build_layout_tree(const std::shared_ptr<Node>& root,
                                              const std::vector<css::Rule>& rules) {
    return convert(root, rules);
}

void reflow(const std::shared_ptr<LayoutNode>& root, double viewport_w,
            double viewport_h) {
    pass1(root, viewport_w, 0.0, viewport_h);
    pass2(root, viewport_w, viewport_h);
}

std::string layout_debug_string(const std::shared_ptr<LayoutNode>& node, int depth) {
    std::string out(depth * 2, ' ');
    std::string label = "?";
    if (node->dom_node) {
        if (node->dom_node->type() == NodeType::Element)
            label = "<" + static_cast<ElementNode*>(node->dom_node.get())->tag_name() + ">";
        else if (node->dom_node->type() == NodeType::Text)
            label = "#text";
        else
            label = "#document";
    }
    char buf[128];
    std::snprintf(buf, sizeof(buf), " %s x=%.0f y=%.0f w=%.0f h=%.0f\n", label.c_str(),
                  node->box.x, node->box.y, node->box.border_box_w(),
                  node->box.border_box_h());
    out += buf;
    for (auto& c : node->children) out += layout_debug_string(c, depth + 1);
    return out;
}

} // namespace ignite
