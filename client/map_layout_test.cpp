// map_layout.h: the changes to the game's map screen, on a small document of the same shape, no game.
// VIMP_SAMPLE_MAP_MAIN may name the game's own (from your own copy) for the full test.
#include "third_party/modsdk/rbf.cpp"
#include "map_layout.cpp"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>

using namespace map_layout;

static int failures = 0;
#define CHECK(x) do { if (!(x)) { ++failures; std::printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)

static Node object(const char* name, std::vector<Node> more = {}) {
    std::vector<Node> c = {rbf::element("Name", name)};
    for (auto& m : more) c.push_back(std::move(m));
    return rbf::make_typed("Item", "rage__fwuiPanel", std::move(c));
}
static Node visibleFrom(const char* path) {
    return rbf::make("Item", {rbf::make("MemberPath", {rbf::element("Path", "Visible")}), rbf::make("BindingSetup", {rbf::element("Path", path)})});
}
static Node children(std::vector<Node> c) { return rbf::make("Children", std::move(c)); }
static std::vector<uint8_t> bytes(Node root) {
    Document d;
    d.wide = true;
    d.root = std::move(root);
    std::vector<uint8_t> out;
    CHECK(rbf::write(d, out, nullptr));
    return out;
}
static const Node* named(const Document& d, const char* name) { return rbf::find_named(const_cast<Node&>(d.root), name); }
// What its Visible follows.
static std::string source(const Node* n) {
    std::string found;
    if (n && n->child("BindingSet"))
        for (auto& link : n->child("BindingSet")->child("LinkRequests")->children)
            if (link.child("MemberPath")->child("Path")->text() == "Visible") found += link.child("BindingSetup")->child("Path")->text() + ";";
    return found;
}
static bool inverted(const Node* n) {
    if (!n || !n->child("BindingSet")) return false;
    const Node* rule = n->child("BindingSet")->child("LinkRequests")->child("Item")->child("Converter");
    for (auto& c : rule->children) if (c.name == "Invert") return c.type == 0x20;
    return false;
}

static void checkMain(const std::vector<uint8_t>& game) {
    CHECK(isMap(game.data(), game.size()));
    std::vector<uint8_t> out;
    std::string why;
    Document d;
    CHECK(build(game.data(), game.size(), out, &why));
    CHECK(rbf::parse(out.data(), out.size(), d, &why));
    const Node* caption = named(d, "PRE_Vimp_Caption");
    CHECK(caption && !caption->child("BindingSet") && caption->child("BehaviorSet"));
    CHECK(caption && rbf::find_named(const_cast<Node&>(*caption), "PRE_TooltipLabel"));
    CHECK(source(named(d, "PAN_Vimp_Caption_Right")) == "ScreenPositionX;" && source(named(d, "PAN_Vimp_Caption_Left")) == "ScreenPositionX;");
    CHECK(inverted(named(d, "PAN_Vimp_Caption_Right")) && !inverted(named(d, "PAN_Vimp_Caption_Left")));  // one at a time
    CHECK(named(d, "PRE_Map_Cursor") && named(d, "IMG_MapCrosshair") && named(d, "PRE_Tab_Brief"));
    int labels = 0;
    std::vector<const Node*> todo{&d.root};
    while (!todo.empty()) {
        const Node* n = todo.back();
        todo.pop_back();
        if (n->child("Name") && n->child("Name")->text() == "PRE_TooltipLabel") ++labels;
        for (auto& c : n->children) todo.push_back(&c);
    }
    CHECK(labels == 2);  // the game's own place is empty
}

static std::vector<uint8_t> file(const char* variable) {
    const char* path = std::getenv(variable);
    if (!path) return {};
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

int main() {
    Node label = object("PRE_TooltipLabel", {rbf::value_bool("Visible", false)});
    label.children.insert(label.children.begin() + 1, rbf::make("LayoutParams", {rbf::value_double("width", 1072),
        rbf::element("widthContentMode", "CONTENT_MODE_RAW"), rbf::element("horizontalAlignment", "HALIGN_LEFT")}));
    Node place = object("PAN_Map_Cursor", {children({object("IMG_MapCrosshair")})});
    place.children.insert(place.children.begin() + 1, rbf::make("BindingSet", {rbf::make("LinkRequests", {})}));
    Node cursorObject = object("PRE_Map_Cursor", {children({object("CV_Map_Cursor", {children({place})})})});
    cursorObject.children.insert(cursorObject.children.begin() + 1, rbf::make("BindingSet", {rbf::make("LinkRequests", {visibleFrom("_hover")})}));
    cursorObject.children.insert(cursorObject.children.begin() + 1, rbf::make("BehaviorSet", {rbf::make("Behaviors", {})}));
    const auto main = bytes(rbf::make("UIScreen", {children({object("SUB_Map", {children({object("GRD_CenterSplit", {children({label})}), cursorObject})}),
        object("PRE_Header_Tabs", {children({object("PRE_Tab_Map"), object("PRE_Tab_Brief")})})})}));
    checkMain(main);
    if (auto real = file("VIMP_SAMPLE_MAP_MAIN"); !real.empty()) checkMain(real);

    std::vector<uint8_t> out;
    CHECK(!isMap(nullptr, 0) && !build(out.data(), 0, out, nullptr));
    auto cut = main;
    cut.resize(cut.size() / 2);
    CHECK(!build(cut.data(), cut.size(), out, nullptr));
    if (!failures) std::puts("map_layout_test: passed");
    return failures != 0;
}
