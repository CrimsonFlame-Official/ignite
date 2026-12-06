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
// the light value (Spark has no dark mode yet).
void expand_background_shorthand(css::ComputedStyle& style) {
    auto it = style.find("background");
    if (it == style.end() || style.count("background-color")) return;
    std::string v = it->second;
    size_t a = v.find_first_not_of(" \t\n\r");
    if (a == std::string::npos) return;
    size_t b = v.find_last_not_of(" \t\n\r");
    v = v.substr(a, b - a + 1);
    // light-dark(light, dark): take the light value.
    if (v.rfind("light-dark(", 0) == 0) {
        size_t comma = v.find(',');
        if (comma == std::string::npos) return;
        v = v.substr(11, comma - 11);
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

// Pass 1: top-down. Resolve widths, x/y origins; recurse.
void pass1(const std::shared_ptr<LayoutNode>& n, double containing_w, double cursor_y,
           double viewport_h) {
    auto& b = n->box;
    auto get = [&](const char* prop) {
        auto it = n->style.find(prop);
        return it == n->style.end() ? "" : it->second;
    };
    std::string ml_s = get("margin-left"), mr_s = get("margin-right");
    bool ml_auto = ml_s == "auto", mr_auto = mr_s == "auto";
    b.margin_l = ml_auto ? 0 : parse_length(ml_s, containing_w, viewport_h);
    b.margin_r = mr_auto ? 0 : parse_length(mr_s, containing_w, viewport_h);
    b.pad_l = parse_length(get("padding-left"), containing_w, viewport_h);
    b.pad_r = parse_length(get("padding-right"), containing_w, viewport_h);
    b.pad_t = parse_length(get("padding-top"), containing_w, viewport_h);
    b.pad_b = parse_length(get("padding-bottom"), containing_w, viewport_h);
    b.border_l = parse_length(get("border-left-width"), containing_w, viewport_h);
    b.border_r = parse_length(get("border-right-width"), containing_w, viewport_h);
    b.border_t = parse_length(get("border-top-width"), containing_w, viewport_h);
    b.border_b = parse_length(get("border-bottom-width"), containing_w, viewport_h);

    double avail = containing_w - b.margin_l - b.margin_r;
    std::string w = get("width");
    std::string mw = get("max-width");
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

    b.x = b.margin_l;
    b.y = cursor_y + parse_length(get("margin-top"), containing_w, viewport_h);

    double child_y = b.y + b.border_t + b.pad_t;
    double child_w = b.content_w;
    for (auto& c : n->children) {
        if (c->dom_node && c->dom_node->type() == NodeType::Text) {
            // anonymous inline: estimate wrapped lines (v0: fixed metrics,
            // 8px/char, 16px line-height). Explicit newlines force breaks;
            // long segments wrap at the content width.
            auto* t = static_cast<TextNode*>(c->dom_node.get());
            const std::string& s = t->content();
            int lines = 0;
            size_t seg_start = 0;
            while (true) {
                size_t nl = s.find('\n', seg_start);
                size_t seg_len = (nl == std::string::npos) ? s.size() - seg_start
                                                           : nl - seg_start;
                // A trailing newline adds no extra line.
                if (seg_start >= s.size() && lines > 0) break;
                double seg_w = static_cast<double>(seg_len) * 8.0;
                int seg_lines = std::max(
                    1, (int)std::ceil(seg_w / std::max(1.0, child_w)));
                lines += seg_lines;
                if (nl == std::string::npos) break;
                seg_start = nl + 1;
            }
            if (lines < 1) lines = 1;
            c->box.content_w = child_w;
            c->box.content_h = lines * 16.0;
            c->box.x = 0;
            c->box.y = child_y;
            child_y += c->box.content_h;
            continue;
        }
        pass1(c, child_w, child_y, viewport_h);
        child_y = c->box.y + c->box.border_box_h() +
                  parse_length(c->style.count("margin-bottom")
                                   ? c->style.at("margin-bottom")
                                   : "",
                               containing_w, viewport_h);
    }
    // stash end cursor for pass 2
    b.content_h = child_y - (b.y + b.border_t + b.pad_t); // provisional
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
