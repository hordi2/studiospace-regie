#pragma once
#include <QString>

class Engine;
class Studio;

// Headless measurement run for prototype 1: renders for N seconds, then writes
// a JSON report. Returns 0 when the run meets the success criterion.
int runBench(Engine &engine, Studio &studio, int seconds, const QString &reportPath);
int runScreensBench(Engine &engine, int seconds, const QString &reportPath);
