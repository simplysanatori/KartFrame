// The Mods tab of the md3 menu: Retro Rewind, Mario Kart Wii Deluxe and other Pulsar packs, and which game
// starts. The data and the actions are in vr/mods_page.h (frame/mods/kartframe_mods.py does the work);
// rows show a label and its choices or state only, explanations are tooltips.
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

// A progress row: what the job does and a bar.
Md3Row Md3ModsProgress(const kf::mods::Pack& pack) {
    Md3Row row;
    row.kind = Md3Row::Kind::Custom;
    row.height = 64.0f;
    const std::string text = pack.text.empty() ? std::string("Working") : pack.text;
    const int percent = pack.percent;
    row.support = text + " " + std::to_string(percent); // what it shows, so a change redraws it
    row.draw = [text, percent](kf::md3::Kit& kit, const kf::md3::Rect& r) {
        namespace Tok = kf::md3::Tok;
        const float x0 = r.x0, x1 = r.x1;
        kit.TextMid(x0, r.y0 + 20.0f, kf::md3::Type::Body, Tok::kOnSurface, kit.Fit(kf::md3::Type::Body, text, x1 - x0 - 72.0f));
        kit.TextMid(x1, r.y0 + 20.0f, kf::md3::Type::Value, Tok::kOnSurfaceVariant, std::to_string(percent) + "%", 2);
        const kf::md3::Rect track{x0, r.y0 + 42.0f, x1, r.y0 + 46.0f};
        kit.Fill(track, 2.0f, Tok::kSurfaceContainerHighest);
        kit.Fill({x0, track.y0, x0 + (x1 - x0) * static_cast<float>(percent) / 100.0f, track.y1}, 2.0f, Tok::kPrimary);
    };
    return row;
}

void Md3ModsPackRows(std::vector<Md3Row>& rows, const kf::mods::Pack& pack, const std::string& running) {
    using kf::md3::ButtonStyle;
    rows.push_back(Md3Section(pack.name));
    const bool installed = pack.state == "installed" || (!pack.edition.empty() && pack.state != "none");
    const int ei = Md3ModsEditionIndex(pack);
    const kf::mods::Edition* edition = ei >= 0 ? &pack.editions[static_cast<size_t>(ei)] : nullptr;

    if (pack.editions.size() > 1) {
        std::vector<std::string> names, tips;
        for (const auto& e : pack.editions) {
            names.push_back(e.name);
            std::string tip = e.tooltip;
            if (e.size) tip += (tip.empty() ? "" : " · ") + kf::mods::SizeText(e.size);
            tips.push_back(tip);
        }
        const std::string id = pack.id;
        Md3Row row = Md3Menu("Edition", "", names, [ei] { return ei; },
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
        rows.push_back(Md3ModsProgress(pack));
        rows.push_back(Md3Button("Cancel", 0, [id = pack.id] { kf::mods::RunHelper({"cancel", id}); }, ButtonStyle::Text));
        return;
    }
    if (!pack.error.empty()) rows.push_back(Md3Text(pack.error));

    if (g_md3Mods.picking == pack.id) {
        const auto files = kf::mods::FileCandidates();
        if (files.empty()) rows.push_back(Md3Text("No packs or disc images in Downloads"));
        for (const auto& f : files) {
            const std::string label = f.name + (f.folder ? "" : "  " + kf::mods::SizeText(f.size));
            rows.push_back(Md3Button(label, 0,
                                     [id = pack.id, path = f.path, ed = edition ? edition->id : std::string()] {
                                         std::vector<std::string> args{"add", id, path};
                                         if (!ed.empty()) args.insert(args.end(), {"--edition", ed});
                                         kf::mods::RunHelper(args);
                                         g_md3Mods.picking.clear();
                                     },
                                     ButtonStyle::Tonal));
        }
        rows.push_back(Md3Button("Cancel", 0, [] { g_md3Mods.picking.clear(); }, ButtonStyle::Text));
        return;
    }

    const bool sameEdition = installed && edition && edition->id == pack.edition;
    if (installed) {
        const bool playing = running == pack.id;
        rows.push_back(Md3Text(std::string(playing ? "Playing" : "Installed") + (pack.version.empty() ? "" : ": " + pack.version)));
        if (!playing) rows.push_back(Md3Button("Play", Md3Icon::kPlayArrow, [id = pack.id] { Md3ModsPlay(id); }, ButtonStyle::Filled,
                                               "Restarts the game."));
    }
    const bool direct = edition && edition->direct;
    if (!installed || !sameEdition) {
        if (direct) {
            const std::string label = std::string(installed ? "Switch to " + edition->name : "Install") +
                                      (edition->size ? "  " + kf::mods::SizeText(edition->size) : "");
            rows.push_back(Md3Button(label, 0,
                                     [id = pack.id, ed = edition->id] { kf::mods::RunHelper({"install", id, "--edition", ed}); },
                                     installed ? ButtonStyle::Tonal : ButtonStyle::Filled, "Downloads and builds it."));
        } else if (!pack.link.empty()) {
            rows.push_back(Md3Button(pack.linkLabel.empty() ? std::string("Get the pack") : pack.linkLabel, Md3Icon::kOpenInNew,
                                     [link = pack.link] { kf::mods::OpenLink(link); }, ButtonStyle::Tonal,
                                     "Opens the page in the browser."));
        }
        rows.push_back(Md3Button("Add from file", 0, [id = pack.id] { g_md3Mods.picking = id; }, ButtonStyle::Tonal,
                                 "A Riivolution zip or folder, or your own disc image, from Downloads."));
    } else {
        rows.push_back(Md3Button("Update", 0, [id = pack.id] { kf::mods::RunHelper({"update", id}); }, ButtonStyle::Tonal,
                                 "Newer pack files; new code is built again."));
    }
    if (installed) {
        if (g_md3Mods.removing == pack.id) {
            rows.push_back(Md3Button("Remove now", 0, [id = pack.id] { kf::mods::RunHelper({"remove", id}); g_md3Mods.removing.clear(); },
                                     ButtonStyle::Danger));
            rows.push_back(Md3Button("Cancel", 0, [] { g_md3Mods.removing.clear(); }, ButtonStyle::Text));
        } else {
            const bool playing = running == pack.id;
            rows.push_back(Md3Button("Remove", 0, [id = pack.id] { g_md3Mods.removing = id; }, ButtonStyle::Danger,
                                     playing ? "Play another game first." : "Saves are kept.", !playing));
        }
    }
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
        rows.push_back(Md3Button("Restart now", Md3Icon::kRestartAlt,
                                 [id = ids[static_cast<size_t>(g_md3Mods.pendingGame)]] { Md3ModsPlay(id); },
                                 kf::md3::ButtonStyle::Filled));
        rows.push_back(Md3Button("Cancel", 0, [] { g_md3Mods.pendingGame = -1; }, kf::md3::ButtonStyle::Text));
    }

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

// The two review renders (KARTFRAME_MENU_RENDER): the tab as it is, and the Deluxe segment with its
// Edition menu open and the pointer on the second edition (its tooltip shows).
void RunMd3ModsRender(const std::string& dir, const std::vector<Md3Row>& header) {
    static Md3Surface surface;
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
        if (rows[static_cast<size_t>(i)].label != "Edition") continue;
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
