// Ignite paint implementation.
#include "paint.h"

#include "dom.h"

namespace ignite {

namespace {
// Layout boxes store x relative to the parent content box, so paint walks
// down accumulating the absolute x. y is already absolute (accumulated in
// layout pass 1). text-align inherits down the tree to the text runs.
void paint_node(const std::shared_ptr<LayoutNode>& n,
                std::vector<PaintCommand>& out, double acc_x,
                const std::string& inherited_align) {
    std::string align = inherited_align;
    if (n->dom_node && n->dom_node->type() == NodeType::Element) {
        auto it = n->style.find("text-align");
        if (it != n->style.end()) align = it->second;
    }
    double abs_x = acc_x + n->box.x;
    auto bg = n->style.find("background-color");
    if (bg != n->style.end()) {
        out.push_back({PaintCmdType::FillRect, abs_x, n->box.y,
                       n->box.border_box_w(), n->box.border_box_h(), bg->second, ""});
    }
    if (n->dom_node && n->dom_node->type() == NodeType::Element) {
        auto* el = static_cast<ElementNode*>(n->dom_node.get());
        std::string tag = el->tag_name();
        if (tag == "img") {
            PaintCommand cmd{PaintCmdType::DrawImage, abs_x, n->box.y,
                             n->box.border_box_w(), n->box.border_box_h(), "", ""};
            cmd.image_url = el->get_attribute("src");
            out.push_back(cmd);
        } else if (tag == "input") {
            std::string type = el->get_attribute("type");
            if (type == "submit" || type == "button" || type == "reset") {
                PaintCommand cmd{PaintCmdType::DrawButton, abs_x, n->box.y,
                                 n->box.border_box_w(), n->box.border_box_h(),
                                 "", el->get_attribute("value")};
                auto bgc = n->style.find("background-color");
                if (bgc != n->style.end()) cmd.bg_color = bgc->second;
                auto fgc = n->style.find("color");
                if (fgc != n->style.end()) cmd.fg_color = fgc->second;
                out.push_back(cmd);
            } else {
                PaintCommand cmd{PaintCmdType::DrawInput, abs_x, n->box.y,
                                 n->box.border_box_w(), n->box.border_box_h(),
                                 "", el->get_attribute("value")};
                cmd.placeholder = el->get_attribute("placeholder");
                auto bgc = n->style.find("background-color");
                if (bgc != n->style.end()) cmd.bg_color = bgc->second;
                auto fgc = n->style.find("color");
                if (fgc != n->style.end()) cmd.fg_color = fgc->second;
                out.push_back(cmd);
            }
        } else if (tag == "button") {
            // Label from all descendant text; the text runs inside are
            // skipped below so the label is not drawn twice.
            std::string label;
            std::vector<std::shared_ptr<Node>> stack{n->dom_node};
            while (!stack.empty()) {
                auto cur = stack.back();
                stack.pop_back();
                if (cur->type() == NodeType::Text)
                    label += static_cast<TextNode*>(cur.get())->content();
                for (auto& c : cur->children()) stack.push_back(c);
            }
            PaintCommand cmd{PaintCmdType::DrawButton, abs_x, n->box.y,
                             n->box.border_box_w(), n->box.border_box_h(), "",
                             label};
            auto bgc = n->style.find("background-color");
            if (bgc != n->style.end()) cmd.bg_color = bgc->second;
            auto fgc = n->style.find("color");
            if (fgc != n->style.end()) cmd.fg_color = fgc->second;
            out.push_back(cmd);
        }
    }
    if (n->dom_node && n->dom_node->type() == NodeType::Text) {
        // Text inside a <button> is drawn by the button's DrawButton
        // command (its label), not as its own run.
        bool inside_button = false;
        for (auto p = n->dom_node->parent(); p; p = p->parent()) {
            if (p->type() == NodeType::Element &&
                static_cast<ElementNode*>(p.get())->tag_name() == "button") {
                inside_button = true;
                break;
            }
        }
        if (!inside_button) {
            auto* t = static_cast<TextNode*>(n->dom_node.get());
            auto fg = n->style.find("color");
            PaintCommand cmd{PaintCmdType::DrawText, abs_x, n->box.y,
                             n->box.content_w, n->box.content_h,
                             fg == n->style.end() ? "#000000" : fg->second, t->content()};
            cmd.text_align = align;
            out.push_back(cmd);
        }
    }
    double child_acc_x = abs_x + n->box.border_l + n->box.pad_l;
    for (auto& c : n->children) paint_node(c, out, child_acc_x, align);
}
} // namespace

std::vector<PaintCommand> paint(const std::shared_ptr<LayoutNode>& root) {
    std::vector<PaintCommand> cmds;
    paint_node(root, cmds, 0.0, "");
    return cmds;
}

} // namespace ignite
