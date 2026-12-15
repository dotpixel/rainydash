#pragma once
#include "widget.h"

#include <memory>

class App;

// Config section names double as widget identifiers.
std::unique_ptr<Widget> MakeClockWidget(App& app);
std::unique_ptr<Widget> MakeCalendarWidget(App& app);
std::unique_ptr<Widget> MakeProcessesWidget(App& app);
std::unique_ptr<Widget> MakeSystemWidget(App& app);
std::unique_ptr<Widget> MakeNetworkWidget(App& app);
std::unique_ptr<Widget> MakeEventsWidget(App& app);
