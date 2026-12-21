// core603_demo's game: every hook of app::GameModule (src/core/app/game_module.h)
// doing nothing, and no set known, so the core's window and headless tool
// build and start without any game (the window stays on its ROMs screen).
// CI's Windows and Android builds (tests/app/CMakeLists.txt). Our code (MIT).
#pragma once
#include "core/app/game_module.h"
#include "core/app/headless.h"
#include "core/ui/frontend.h"
#include "core/ui/logo.h"
#include "core/ui/settings.h"
#include "core/video/wide_layout.h"

namespace demo {

// no lines of its own in settings.ini
struct Lines : ui::GameLines {
    bool load_line(const char*, const std::string&, int) override { return false; }
    void save_lines(FILE*) const override {}
};

// no rows of its own in the menus
struct Rows : ui::GameRows {
    void rows(Slot, const std::string&, const ui::GameList&, std::vector<ui::GameRow>& out) const override { out.clear(); }
    int rows_key(const std::string&, const ui::GameList&) const override { return 0; }
    std::string value_text(const std::string&, int, int) const override { return ""; }
    bool toggle(const std::string&, int) const override { return false; }
    ui::Request activate(const std::string&, int, int, int, ui::PageMove&) override { return ui::Request::None; }
    bool free_play(const std::string&) const override { return false; }
    std::vector<ui::GameChoice> choices(const ui::GameList&) const override { return {}; }
    int chosen(const std::string&, const ui::GameList&) const override { return 0; }
    void choose(const ui::GameChoice&) override {}
};

// plain widescreen
struct Wide : m3::WideLayout {
    bool frame(const m3::Scene&, int) override { return false; }
    void layers(const m3::Scene&, uint32_t*, uint32_t*, int, const uint8_t*) override {}
    void viewport_shifts(const m3::Scene&, float, std::vector<float>&) override {}
};

struct Headless : app::HeadlessGame {
    ui::LogoBoard logo_board() override { return {}; }
};

class Module : public app::GameModule {
public:
    // ---- identity
    std::string name() const override { return "core603 demo"; }
    std::string version() const override { return "test"; }
    ui::ProgramText program_text() const override {
        ui::ProgramText t;
        t.name = "core603 demo"; t.version = "test";
        t.tagline = "the core's test app"; t.caption = "no game";
        t.program = "core603_demo"; t.headless = "core603_demo_headless"; t.app_id = "org.core603.demo";
        return t;
    }
    // a set no table knows: never made, so the window asks for ROMs
    std::vector<app::GameSet> sets() const override { return {{"demo", "core603 demo"}}; }
    std::vector<std::string> prepare_sets() const override { return {}; }
    std::string romsets() const override { return R"({"sets": {}})"; }
    std::string window_title(const std::string&) const override { return "core603 demo"; }
    std::string roms_title(const std::string&) const override { return "core603 demo"; }
    std::string roms_hint(const std::string&) const override { return ""; }
    std::string usage() const override { return ""; }
    app::HeadlessGame* headless() override { return &headless_; }

    // ---- set-up
    void register_looks() override {}
    ui::GameLines* lines() override { return &lines_; }
    ui::GameRows* rows() override { return &rows_; }
    std::unique_ptr<m3::WideLayout> wide_layout() override { return std::make_unique<Wide>(); }
    void render_flags() override {}
    void prepare(app::Shell&) override {}
    std::vector<std::string> prepare_tags() override { return {}; }
    void prep_looked() override {}
    void attach(m3::Model3&) override {}
    void save_moved(const std::string&) override {}
    void board_ready() override {}
    void stop() override {}

    // ---- board life
    app::Link link() const override { return app::Link::NONE; }
    bool before_restart(m3::Model3&) override { return true; }
    void set_loaded(m3::Model3&) override {}
    void eeprom_in(m3::Model3&, bool) override {}
    void link_start(m3::Model3&) override {}
    void music(int) override {}
    bool hold(m3::Model3&) override { return false; }
    bool booted(m3::Model3&) override { return true; }
    bool fast(m3::Model3&) override { return false; }
    void inputs(m3::Model3&) override {}
    void after_frame(m3::Model3&) override {}
    void scene(m3::Model3&, m3::Scene&) override {}
    std::string slow_status(m3::Model3&) override { return ""; }
    void numbers(m3::Model3&, app::GameNumbers&) override {}
    std::string dump_state(m3::Model3&) override { return ""; }
    void dump(FILE*, m3::Model3&, const m3::Scene*) override {}
    bool audio(m3::Model3&, int) override { return false; }
    void sheets(m3::Model3&, app::SheetCopy&, bool) override {}
    std::unique_ptr<app::FrameExtra> new_extra() override { return std::make_unique<app::FrameExtra>(); }
    void publish(m3::Model3&, m3::TileMem&, app::FrameExtra*) override {}

    // ---- the picture
    int layers_key(int) override { return 0; }
    void below(const app::FrameExtra*, const m3::Scene*, uint32_t*, int, int) override {}
    void above(const app::FrameExtra*, uint32_t*, int) override {}
    const uint32_t* overlay(const app::FrameExtra*, int) override { return nullptr; }
    const void* graft_sheets(const m3::Scene*, const uint16_t*[2], std::shared_ptr<const void>&) override { return nullptr; }

    // ---- main thread
    void frame_start(double) override {}
    bool frame_input(double) override { return true; }
    void screen_input(float, bool, bool, bool, ui::Input&) override {}
    void request(double) override {}
    void settings_changed() override {}
    void arcade_changed() override {}
    void game_chosen() override {}
    void game_changed() override {}
    void quit_to_menu() override {}
    bool pad_racing() override { return false; }
    bool pad_selecting() override { return false; }

private:
    Lines lines_;
    Rows rows_;
    Headless headless_;
};

} // namespace demo
