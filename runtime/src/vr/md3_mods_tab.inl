// The Mods tab of the md3 menu: Retro Rewind, Mario Kart Wii Deluxe and other Pulsar packs, and which game
// starts. The data and the actions are in vr/mods_page.h (the kit's kartframe-mods does the work); rows
// show a label and its choices or state only, explanations are tooltips.
// Included into md3_settings_menu.inl (settings_overlay.cpp's anonymous namespace).

struct Md3ModsUi {
    std::map<std::string, std::string> editions; ///< the chosen edition per pack ([mods] edition_<id>)
    bool editionsLoaded = false;
    int pendingGame = -1;   ///< the Game row's choice before "Restart now"
    std::string removing;   ///< a pack whose Remove waits for "Remove now"
    std::string picking;    ///< a pack whose Add from file lists the files
};
Md3ModsUi g_md3Mods;

std::string Md3ModsEditionKey(const std::string& id) {
    std::string key = "edition_";
    for (const char c : id) key.push_back(c == '-' ? '_' : c);
    return key;
}

void Md3ModsLoadEditions() {
    if (g_md3Mods.editionsLoaded) return;
    g_md3Mods.editionsLoaded = true;
    try {
        const toml::value doc = toml::parse(RuntimeConfigFile::ResolveConfigPath().string());
        if (doc.contains("mods") && doc.at("mods").is_table()) {
            for (const auto& [key, value] : doc.at("mods").as_table()) {
                if (key.rfind("edition_", 0) == 0 && value.is_string()) g_md3Mods.editions[key] = value.as_string();
            }
        }
    } catch (const std::exception&) {
    }
}

// The edition the pack's rows act on: the player's choice, else the installed one, else the first.
int Md3ModsEditionIndex(const kf::mods::Pack& pack) {
    Md3ModsLoadEditions();
    const auto chosen = g_md3Mods.editions.find(Md3ModsEditionKey(pack.id));
    for (const std::string& want : {chosen != g_md3Mods.editions.end() ? chosen->second : std::string(), pack.edition}) {
        for (int i = 0; i < static_cast<int>(pack.editions.size()); ++i) {
            if (!want.empty() && pack.editions[static_cast<size_t>(i)].id == want) return i;
        }
    }
    return pack.editions.empty() ? -1 : 0;
}

// Ends the game so kartframe.sh starts the chosen one (status 75), as the window's close does otherwise.
[[noreturn]] void Md3ModsRestart() {
    RT_LOG(RT_TAG_RUNTIME) << "mods: restarting into " << kf::mods::Current().selected << std::endl;
    settings_overlay::ReleaseControllers();
    WindowPlacementPersistence::Flush(true);
    aurora_store_pipeline_caches();
    std::_Exit(75);
}

void Md3ModsPlay(const std::string& id) {
    if (kf::mods::WriteSelection(id)) Md3ModsRestart();
}

// A list item: the label and its status on the left, the buttons that apply on the right.
Md3Row Md3ModsItem(std::string label, std::string status, std::vector<kf::md3::RowAction> actions, bool error = false) {
    Md3Row row;
    row.kind = Md3Row::Kind::Item;
    row.label = std::move(label);
    row.support = std::move(status);
    row.actions = std::move(actions);
    row.support_error = error;
    return row;
}

kf::md3::RowAction Md3ModsAction(std::string label, kf::md3::ButtonStyle style, std::function<void()> action,
                                 std::string tooltip = {}, char32_t icon = 0, bool enabled = true) {
    kf::md3::RowAction a;
    a.label = std::move(label);
    a.style = style;
    a.action = std::move(action);
    a.tooltip = std::move(tooltip);
    a.icon = icon;
    a.enabled = enabled;
    return a;
}

void Md3ModsPackRows(std::vector<Md3Row>& rows, const kf::mods::Pack& pack, const std::string& running) {
    using kf::md3::ButtonStyle;
    const bool installed = pack.state == "installed" || (!pack.edition.empty() && pack.state != "none");
    const int ei = Md3ModsEditionIndex(pack);
    const kf::mods::Edition* edition = ei >= 0 ? &pack.editions[static_cast<size_t>(ei)] : nullptr;
    const std::string id = pack.id;

    if (pack.editions.size() > 1) { // the Edition menu: its own row, above the pack's
        std::vector<std::string> names, tips;
        for (const auto& e : pack.editions) {
            names.push_back(e.name);
            std::string tip = e.tooltip;
            if (e.size) tip += (tip.empty() ? "" : " · ") + kf::mods::SizeText(e.size);
            tips.push_back(tip);
        }
        // "Deluxe Edition": the pack's short name, so the row says which pack it is for.
        std::string shortName = pack.name;
        if (shortName.rfind("Mario Kart Wii ", 0) == 0) shortName.erase(0, 15);
        Md3Row row = Md3Menu(shortName + " Edition", "", names, [ei] { return ei; },
                             [id, editions = pack.editions](int i) {
                                 if (i < 0 || i >= static_cast<int>(editions.size())) return;
                                 const std::string key = Md3ModsEditionKey(id);
                                 g_md3Mods.editions[key] = editions[static_cast<size_t>(i)].id;
                                 RuntimeConfigFile::WriteSetting("mods", key, RuntimeConfigFile::FormatString(editions[static_cast<size_t>(i)].id));
                             },
                             !pack.working);
        row.option_tooltips = std::move(tips);
        rows.push_back(std::move(row));
    }

    if (pack.working) {
        // The item says what runs; the bar under it always has its percentage (0% until the first value).
        const std::string text = pack.text.empty() ? std::string("Starting") : pack.text;
        rows.push_back(Md3ModsItem(pack.name, text,
                                   {Md3ModsAction("Cancel", ButtonStyle::Text, [id] { kf::mods::RunHelper({"cancel", id}); })}));
        rows.push_back(kf::md3::ProgressRow(pack.percent));
        return;
    }

    const bool playing = installed && running == pack.id;
    std::string status;
    if (installed) {
        status = kf::mods::InstalledText(pack, playing);
    } else {
        status = std::string("Not installed") + (edition && edition->size ? " · " + kf::mods::SizeText(edition->size) : "");
    }
    const bool error = !pack.error.empty();
    if (error) status = pack.error;

    if (g_md3Mods.picking == pack.id) { // Add from file: the files, each its own item
        rows.push_back(Md3ModsItem(pack.name, "Choose a file", {Md3ModsAction("Cancel", ButtonStyle::Text, [] { g_md3Mods.picking.clear(); })}));
        const auto files = kf::mods::FileCandidates();
        if (files.empty()) rows.push_back(Md3Text("No packs or disc images in Downloads"));
        for (const auto& f : files) {
            rows.push_back(Md3ModsItem(f.name, f.folder ? std::string("Folder") : kf::mods::SizeText(f.size),
                                       {Md3ModsAction("Add", ButtonStyle::Tonal,
                                                      [id, path = f.path, ed = edition ? edition->id : std::string()] {
                                                          std::vector<std::string> args{"add", id, path};
                                                          if (!ed.empty()) args.insert(args.end(), {"--edition", ed});
                                                          kf::mods::RunHelper(args);
                                                          g_md3Mods.picking.clear();
                                                      })}));
        }
        return;
    }
    if (g_md3Mods.removing == pack.id) {
        rows.push_back(Md3ModsItem(pack.name, status,
                                   {Md3ModsAction("Cancel", ButtonStyle::Text, [] { g_md3Mods.removing.clear(); }),
                                    Md3ModsAction("Remove now", ButtonStyle::ErrorText,
                                                  [id] { kf::mods::RunHelper({"remove", id}); g_md3Mods.removing.clear(); },
                                                  "Saves are kept.")},
                                   error));
        return;
    }

    std::vector<kf::md3::RowAction> actions;
    const bool sameEdition = installed && edition && edition->id == pack.edition;
    const bool direct = edition && edition->direct;
    const auto addFromFile = [&] {
        actions.push_back(Md3ModsAction("Add from file", ButtonStyle::Outlined, [id] { g_md3Mods.picking = id; },
                                        "A Riivolution zip or folder, or your own disc image, from Downloads."));
    };
    const auto getIt = [&](bool switching) {
        if (direct) {
            actions.push_back(Md3ModsAction(switching ? "Switch to " + edition->name : std::string("Install"), ButtonStyle::Filled,
                                            [id, ed = edition->id] { kf::mods::RunHelper({"install", id, "--edition", ed}); },
                                            "Downloads and builds it."));
        } else if (!pack.link.empty()) {
            actions.push_back(Md3ModsAction(pack.linkLabel.empty() ? std::string("Get the pack") : pack.linkLabel, ButtonStyle::Tonal,
                                            [link = pack.link] { kf::mods::OpenLink(link); }, "Opens the page in the browser.",
                                            Md3Icon::kOpenInNew));
        }
        addFromFile();
    };
    if (!installed) {
        getIt(false);
    } else if (!sameEdition) {
        getIt(true);
    } else {
        // Built for an older version of KartFrame (an app update came since): the rebuild first (usually only the
        // link). Play is offered again once it is done.
        if (pack.stale) {
            actions.push_back(Md3ModsAction("Rebuild for this version", ButtonStyle::Filled, [id] { kf::mods::RunHelper({"rebuild", id}); },
                                            "Builds it for this version of KartFrame."));
        } else if (!playing) {
            actions.push_back(Md3ModsAction("Play", ButtonStyle::Filled, [id] { Md3ModsPlay(id); }, "Restarts the game.", Md3Icon::kPlayArrow));
        }
        if (pack.update) {
            actions.push_back(Md3ModsAction("Update", ButtonStyle::Outlined, [id] { kf::mods::RunHelper({"update", id}); },
                                            "Newer pack files; new code is built again."));
        }
        actions.push_back(Md3ModsAction("Remove", ButtonStyle::ErrorText, [id] { g_md3Mods.removing = id; },
                                        playing ? "Play another game first." : "Saves are kept.", 0, !playing));
    }
    rows.push_back(Md3ModsItem(pack.name, status, std::move(actions), error));
}

Md3Tab Md3ModsTab() {
    Md3Tab tab{"Mods", Md3Icon::kPlayArrow, "Mods", {}};
    auto& rows = tab.rows;
    const kf::mods::Status& status = kf::mods::Current();
    if (!status.available) {
        rows.push_back(Md3Text("Not available in this build"));
        return tab;
    }
    const std::string running = kf::mods::RunningId();

    // What starts: the base game or an installed pack. A change waits for "Restart now".
    std::vector<std::string> games{"Mario Kart Wii"};
    std::vector<std::string> ids{"base"};
    for (const auto& pack : status.packs) {
        if (pack.state == "installed") {
            games.push_back(pack.name);
            ids.push_back(pack.id);
        }
    }
    int current = 0;
    for (int i = 0; i < static_cast<int>(ids.size()); ++i) {
        if (ids[static_cast<size_t>(i)] == running) current = i;
    }
    if (g_md3Mods.pendingGame >= static_cast<int>(ids.size())) g_md3Mods.pendingGame = -1;
    const int shown = g_md3Mods.pendingGame >= 0 ? g_md3Mods.pendingGame : current;
    rows.push_back(Md3Menu("Game", "Switching restarts the game.", games, [shown] { return shown; },
                           [current](int i) { g_md3Mods.pendingGame = i == current ? -1 : i; }));
    if (g_md3Mods.pendingGame >= 0) {
        rows.push_back(Md3ModsItem("Restart to play " + games[static_cast<size_t>(g_md3Mods.pendingGame)], "",
                                   {Md3ModsAction("Cancel", kf::md3::ButtonStyle::Text, [] { g_md3Mods.pendingGame = -1; }),
                                    Md3ModsAction("Restart now", kf::md3::ButtonStyle::Filled,
                                                  [id = ids[static_cast<size_t>(g_md3Mods.pendingGame)]] { Md3ModsPlay(id); }, "",
                                                  Md3Icon::kRestartAlt)}));
    }
    if (!status.packs.empty()) rows.push_back(Md3Section("Packs"));
    for (const auto& pack : status.packs) Md3ModsPackRows(rows, pack, running);
    return tab;
}

void Md3ModsWritePpm(const kf::md3::SettingsMenu& menu, const std::vector<Md3Tab>& tabs, int tab, const std::string& path) {
    constexpr float kPx = 1.8f;
    float bottom = 0.0f;
    for (int r = 0; r < static_cast<int>(tabs[static_cast<size_t>(tab)].rows.size()); ++r) {
        bottom = std::max(bottom, menu.RowBoxOf(tabs, r).y1);
    }
    const auto& canvas = menu.Canvas();
    const int height = std::clamp(static_cast<int>(std::ceil((bottom + 24.0f) * kPx)), 1080, canvas.h);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << "P6\n" << canvas.w << ' ' << height << "\n255\n";
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < canvas.w; ++x) {
            const uint32_t p = canvas.px[static_cast<size_t>(y) * static_cast<size_t>(canvas.w) + static_cast<size_t>(x)];
            const char rgb[3] = {static_cast<char>(p & 255), static_cast<char>((p >> 8) & 255), static_cast<char>((p >> 16) & 255)};
            out.write(rgb, 3);
        }
    }
}

// KARTFRAME_MODS_AUTOTEST=<pack>[:<edition>] (a desktop test run, with KARTFRAME_MENU_RENDER): presses the
// pack's Install button on the real Mods tab, then renders the tab each time the pack's row changes until
// the job ends (two minutes at most): <dir>/14-mods-install-NN.ppm, and a log line per change with the
// row's text and the bar's percentage. Holds the game thread meanwhile; a test run only.
void RunMd3ModsAutotest(const std::string& dir, const std::vector<Md3Row>& header, Md3Surface& surface, const std::string& spec) {
    const std::string id = spec.substr(0, spec.find(':'));
    if (spec.find(':') != std::string::npos) g_md3Mods.editions[Md3ModsEditionKey(id)] = spec.substr(spec.find(':') + 1);
    const auto modsTabOf = [](const std::vector<Md3Tab>& tabs) {
        for (int i = 0; i < static_cast<int>(tabs.size()); ++i) {
            if (tabs[static_cast<size_t>(i)].label == "Mods") return i;
        }
        return -1;
    };
    kf::mods::Invalidate();
    auto tabs = BuildMd3Tabs(surface, false);
    const int modsTab = modsTabOf(tabs);
    if (modsTab < 0) {
        RT_LOG(RT_TAG_RUNTIME) << "mods autotest: no Mods tab" << std::endl;
        return;
    }
    std::string name;
    for (const auto& pack : kf::mods::Current().packs) {
        if (pack.id == id) name = pack.name;
    }
    bool pressed = false;
    for (const auto& row : tabs[static_cast<size_t>(modsTab)].rows) {
        if (row.label != name || pressed) continue;
        for (const auto& action : row.actions) {
            if (action.label == "Install" && action.action) {
                RT_LOG(RT_TAG_RUNTIME) << "mods autotest: pressing Install on " << name << std::endl;
                action.action();
                pressed = true;
            }
        }
    }
    if (!pressed) {
        RT_LOG(RT_TAG_RUNTIME) << "mods autotest: no Install button for " << id << std::endl;
        return;
    }
    std::string last;
    int frame = 0;
    bool sawWork = false;
    const auto until = std::chrono::steady_clock::now() + std::chrono::minutes(2);
    while (std::chrono::steady_clock::now() < until) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        kf::mods::Invalidate();
        tabs = BuildMd3Tabs(surface, false);
        const auto& rows = tabs[static_cast<size_t>(modsTab)].rows;
        std::string text, bar;
        for (size_t i = 0; i < rows.size(); ++i) {
            if (rows[i].label != name) continue;
            text = rows[i].support;
            if (i + 1 < rows.size() && rows[i + 1].kind == Md3Row::Kind::Custom) bar = rows[i + 1].support;
        }
        bool working = false, done = false;
        for (const auto& pack : kf::mods::Current().packs) {
            if (pack.id != id) continue;
            working = pack.working;
            done = !pack.working && (pack.state == "installed" || pack.state == "failed");
        }
        sawWork |= working;
        const std::string now = text + "|" + bar;
        if (now != last) {
            last = now;
            RT_LOG(RT_TAG_RUNTIME) << "mods autotest: " << name << ": \"" << text << "\"" << (bar.empty() ? "" : " bar " + bar) << std::endl;
            kf::md3::SettingsMenu menu(1440, 1080 * 6, 1.8f);
            menu.SetActiveTab(modsTab);
            menu.Update(tabs, header, {});
            char file[64];
            std::snprintf(file, sizeof(file), "/14-mods-install-%02d.ppm", frame++);
            Md3ModsWritePpm(menu, tabs, modsTab, dir + file);
        }
        if (sawWork && done) break;
    }
    RT_LOG(RT_TAG_RUNTIME) << "mods autotest: done, " << frame << " renders" << std::endl;
}

// The two review renders (KARTFRAME_MENU_RENDER): the tab as it is, and the Deluxe segment with its
// Edition menu open and the pointer on the second edition (its tooltip shows).
void RunMd3ModsRender(const std::string& dir, const std::vector<Md3Row>& header) {
    static Md3Surface surface;
    if (const char* spec = std::getenv("KARTFRAME_MODS_AUTOTEST"); spec && *spec) {
        RunMd3ModsAutotest(dir, header, surface, spec);
        return;
    }
    constexpr int kWidth = 1440, kTall = 1080 * 6;
    constexpr float kPx = 1.8f;
    kf::mods::Invalidate();
    auto tabs = BuildMd3Tabs(surface, false);
    int modsTab = -1;
    for (int i = 0; i < static_cast<int>(tabs.size()); ++i) {
        if (tabs[static_cast<size_t>(i)].label == "Mods") modsTab = i;
    }
    if (modsTab < 0) return;
    {
        kf::md3::SettingsMenu menu(kWidth, kTall, kPx);
        menu.SetActiveTab(modsTab);
        menu.Update(tabs, header, {});
        Md3ModsWritePpm(menu, tabs, modsTab, dir + "/13-mods.ppm");
    }
    const auto& rows = tabs[static_cast<size_t>(modsTab)].rows;
    for (int i = 0; i < static_cast<int>(rows.size()); ++i) {
        if (rows[static_cast<size_t>(i)].kind != Md3Row::Kind::Menu || rows[static_cast<size_t>(i)].label == "Game") continue;
        kf::md3::SettingsMenu menu(kWidth, kTall, kPx);
        menu.SetActiveTab(modsTab);
        menu.Update(tabs, header, {});
        kf::md3::Rect control{};
        for (const auto& item : menu.Layout(tabs, header)) {
            if (item.part == kf::md3::SettingsMenu::Item::Part::Row && item.index == i) control = item.rect;
        }
        // Press and release on the menu button (it opens), then rest on the second option.
        const float cx = control.Cx() * kPx, cy = control.Cy() * kPx;
        menu.Update(tabs, header, {true, cx, cy, true, 0.0f, 0});
        menu.Update(tabs, header, {true, cx, cy, false, 0.0f, 0});
        const float optionY = (control.y1 + 4.0f + 8.0f + kf::md3::Kit::MenuItemHeight() * 1.5f) * kPx;
        menu.Update(tabs, header, {true, cx, optionY, false, 0.0f, 0});
        menu.Invalidate();
        menu.Update(tabs, header, {true, cx, optionY, false, 0.0f, 0});
        Md3ModsWritePpm(menu, tabs, modsTab, dir + "/13b-mods-deluxe-editions.ppm");
        break;
    }
}
