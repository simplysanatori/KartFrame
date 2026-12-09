// The System tab's Updates section: KartFrame's own updates. The data is vr/mods_page.h's AppUpdate; the kit's
// kartframe-mods app-update does the work (tools/mods/app_update.h): kartframe.sh asks GitHub once a day, Update
// downloads and installs the new release while the game runs, and Restart now starts it (exit 75, the wrapper
// starts again from the new files). Boto VR's wording, in KartFrame's sentence case.
// Included into md3_settings_menu.inl after md3_mods_tab.inl (it uses its list item and action helpers).

[[noreturn]] void Md3UpdateRestart() {
    RT_LOG(RT_TAG_RUNTIME) << "update: restarting into KartFrame " << kf::mods::Current().update.installed << std::endl;
    settings_overlay::ReleaseControllers();
    WindowPlacementPersistence::Flush(true);
    aurora_store_pipeline_caches();
    std::_Exit(75);
}

void Md3UpdateRows(std::vector<Md3Row>& rows) {
    using kf::md3::ButtonStyle;
    const kf::mods::AppUpdate& u = kf::mods::Current().update;
    // A development install (no VERSION) or no helper: no section.
    if (!u.available && !u.Ready() && !u.working) return;
    rows.push_back(Md3Section("Updates"));
    rows.push_back(Md3Switch("Check for updates", "Checks GitHub once a day for a new version.",
                             [] { return RuntimeConfigFile::UpdatesCheckEnabled(); },
                             [](bool v) { RuntimeConfigFile::SetUpdatesCheck(v); }));
    if (u.Ready()) {
        rows.push_back(Md3ModsItem("KartFrame " + u.installed, "Installed",
                                   {Md3ModsAction("Restart now", ButtonStyle::Filled, [] { Md3UpdateRestart(); })}));
        return;
    }
    if (u.working) {
        std::vector<kf::md3::RowAction> actions;
        if (u.cancellable) {
            actions.push_back(Md3ModsAction("Cancel", ButtonStyle::Text, [] { kf::mods::RunHelper({"app-update", "cancel"}); }));
        }
        // The bar under it always has its percentage (0% until the first value).
        rows.push_back(Md3ModsItem(u.latest.empty() ? std::string("Updating KartFrame") : "Updating to KartFrame " + u.latest,
                                   u.text.empty() ? std::string("Starting") : u.text,
                                   std::move(actions)));
        rows.push_back(kf::md3::ProgressRow(u.percent));
        return;
    }
    if (!u.latest.empty()) {
        const bool error = !u.error.empty();
        rows.push_back(Md3ModsItem("Update available: KartFrame " + u.latest, error ? u.error : kf::mods::SizeText(u.size),
                                   {Md3ModsAction("Update", ButtonStyle::Filled,
                                                  [] { kf::mods::RunHelper({"app-update", "install"}); },
                                                  "Installs it while you play; Restart now starts it.")},
                                   error));
        return;
    }
    const bool error = !u.checkError.empty();
    rows.push_back(Md3ModsItem("KartFrame " + u.installed,
                               error ? u.checkError : (u.checked > 0 ? std::string("Up to date") : std::string()), {}, error));
}
