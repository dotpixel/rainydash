# rainydash design principles

[Русская версия](principles.ru.md) · [README](../README.md)

A glance at the desktop should answer a question without interrupting your work. Use these principles to decide what belongs in rainydash.

1. **Useful without setup.** Keep the default distribution a single native Windows executable. The basic widgets must work without installing a runtime, signing in or connecting a service.
2. **Local first.** Keep settings and measurements on the machine. No telemetry. Document every network request, its frequency and how to disable it. Treat private calendar URLs and access tokens as credentials.
3. **Readable at a glance.** Give important values a stable position. Don't rotate views automatically, steal focus or require a hover to see the main reading. Keep the CPU leaders visible during a build.
4. **One visual language.** Reuse the same typography, spacing, units and status colors across widgets. Reserve warnings for conditions worth acting on. Distinguish unavailable data from zero.
5. **Update only what changed.** React to events where possible. Sample counters at a sensible interval, avoid polling unused sources and redraw only affected widgets. A static desktop needs no animation loop.
6. **Measure the cost.** Compare CPU time and private working set before and after a change on the same machine with the same configuration and sampling period. Aim for roughly 20–30 MB of private working set for the default six widgets, not a hard limit or a guarantee on every PC.
7. **Keep integrations optional.** Prefer general-purpose displays over widgets tied to one employer or tool. New data sources should be able to supply readings without rebuilding rainydash or giving it credentials for unrelated services. A slow or missing source must not block the desktop or the program it monitors.
