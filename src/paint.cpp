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
    if (n->dom_node && n->dom_node->type() == NodeType::Text) {
        auto* t = static_cast<TextNode*>(n->dom_node.get());
        auto fg = n->style.find("color");
        PaintCommand cmd{PaintCmdType::DrawText, abs_x, n->box.y,
                         n->box.content_w, n->box.content_h,
                         fg == n->style.end() ? "#000000" : fg->second, t->content()};
        cmd.text_align = align;
        out.push_back(cmd);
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
