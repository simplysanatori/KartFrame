// System > Troubleshooting > Report a problem (problem_report.h) as a page of the Material 3 menu, on
// the headset panel and in the desktop's F10 window. The page is the crash question's (crash_prompt.inl)
// for this session: see what's sent, Send report, Cancel. Send report only answers; the launch
// wrapper sends. Included into md3_settings_menu.inl, before UpdateMd3Menu.

problem_report::Flow g_problemReport;
bool g_problemReportDetails = false;

void OpenProblemReport() {
    if (g_problemReport.IsOpen()) return;
    g_problemReportDetails = false;
    g_problemReport.Open(problem_report::Flow::FromEnvironment(RuntimeConfigFile::ApplicationDataDirectory(),
                                                               RuntimeConfigFile::ResolveConfigPath(),
                                                               mkw::vr::OpenXRIsRunning()));
    RT_LOG(RT_TAG_RUNTIME) << "problem report: Report a problem (nothing is sent without Send report)" << std::endl;
}

// The page's rows, made again only when the flow or See what's sent changes (the log has thousands
// of lines).
const std::vector<Md3Tab>& BuildMd3ProblemReportPage() {
    using Stage = problem_report::Flow::Stage;
    static unsigned builtVersion = ~0u;
    static bool builtDetails = false;
    static std::vector<Md3Tab> page;
    const auto view = g_problemReport.Get();
    if (view.version == builtVersion && g_problemReportDetails == builtDetails && !page.empty()) return page;
    builtVersion = view.version;
    builtDetails = g_problemReportDetails;
    page.assign(1, Md3Tab{"Report", Md3Icon::kBugReport, "Report a problem", {}});
    auto& rows = page.front().rows;
    const auto cancel = [](const char* label) {
        return Md3Button(label, 0, [] {
            g_problemReport.Cancel();
            RT_LOG(RT_TAG_RUNTIME) << "problem report: not sent, deleted" << std::endl;
        }, kf::md3::ButtonStyle::Text);
    };
    switch (view.stage) {
    case Stage::Closed:
        break;
    case Stage::Preparing:
        rows.push_back(Md3Text("Making the report · " + Md3Percent(view.progress * 100.0f)));
        rows.push_back(cancel("Cancel"));
        break;
    case Stage::Ready:
    case Stage::Failed:
        if (view.stage == Stage::Failed) {
            rows.push_back(Md3Text(view.error.empty() ? std::string("Couldn't send the report. It's kept, so you can try again.")
                                                      : "Couldn't send the report: " + view.error + " It's kept, so you can try again."));
        } else if (view.kept) {
            rows.push_back(Md3Text("This report wasn't sent. " + view.summary));
        }
        rows.push_back(Md3Text(
            view.sendable ? "Send this report so I can look into the problem? It goes to Sentry, a crash reporting service, "
                            "and only if you choose Send report."
                          : "This build can't send reports. Run collect-logs.sh from the KartFrame tools folder and attach "
                            "the archive to a GitHub issue."));
        rows.push_back(Md3Text("It has this session's game and launch logs, the KartFrame version, your GPU and driver, "
                               "and your settings. User names in folder paths, your computer name, network names and "
                               "addresses, serial numbers, Steam ids and email addresses are removed."));
        if (view.sendable) {
            rows.push_back(Md3Button("Send report", 0, [] {
                if (g_problemReport.Send(std::chrono::steady_clock::now()))
                    RT_LOG(RT_TAG_RUNTIME) << "problem report: the player chose Send report" << std::endl;
            }, kf::md3::ButtonStyle::Filled));
        }
        rows.push_back(Md3Button(g_problemReportDetails ? "Hide what's sent" : "See what's sent", 0,
                                 [] { g_problemReportDetails = !g_problemReportDetails; }));
        rows.push_back(cancel(view.kept || view.stage == Stage::Failed ? "Don't send" : "Cancel"));
        if (g_problemReportDetails) {
            rows.push_back(Md3Section("What's sent"));
            size_t at = 0;
            while (at < view.whats_sent.size()) {
                size_t end = view.whats_sent.find('\n', at);
                if (end == std::string::npos) end = view.whats_sent.size();
                std::string line = view.whats_sent.substr(at, end - at);
                rows.push_back(Md3Text(line.empty() ? std::string(" ") : std::move(line)));
                at = end + 1;
            }
        }
        break;
    case Stage::Sending:
        rows.push_back(Md3Text("Sending..."));
        break;
    case Stage::Sent:
        rows.push_back(Md3Text("Report sent"));
        rows.push_back(Md3Text("Thank you. Report ID: " + view.event_id.substr(0, 8)));
        rows.push_back(Md3Button("OK", 0, [] { g_problemReport.Close(); }, kf::md3::ButtonStyle::Filled));
        break;
    case Stage::Error:
        rows.push_back(Md3Text("Couldn't make the report. " + view.error));
        rows.push_back(Md3Button("OK", 0, [] { g_problemReport.Close(); }, kf::md3::ButtonStyle::Filled));
        break;
    }
    return page;
}

// The page on `surface` in place of the tabs while it is open (from the top; the tab the menu was on
// comes back after). False when it is closed. `changed`: the canvas was redrawn.
bool UpdateMd3ProblemReport(Md3Surface& surface, const std::vector<Md3Row>& header, const kf::md3::Pointer& pointer,
                            bool* changed) {
    g_problemReport.Update(std::chrono::steady_clock::now());
    if (!g_problemReport.IsOpen()) {
        if (surface.reporting) {
            surface.reporting = false;
            surface.menu->SetActiveTab(surface.tab_before_report);
        }
        return false;
    }
    if (!surface.reporting) {
        surface.reporting = true;
        surface.tab_before_report = surface.menu->ActiveTab();
        surface.menu->SetActiveTab(0);
    }
    *changed = surface.menu->Update(BuildMd3ProblemReportPage(), header, pointer);
    return true;
}
