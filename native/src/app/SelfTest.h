#pragma once

#include "tracking/InferenceContext.h"

#include <QString>
#include <QTextStream>

// Headless checks, run from the command line (see main.cpp).

// Solver checks on synthetic landmarks built from the rig itself. Returns 0 when all pass.
int runSolverSelfTest(QTextStream &out);
// Prints how much simulated tracking noise reaches the avatar (flicks, shake, lag).
int runJitterBenchmark(QTextStream &out);

// Opens each camera briefly and prints the first frame's format and orientation metadata
// (no image data is kept). Needs a running QApplication event loop context.
int runCameraProbe(QTextStream &out);
// Opens every microphone for one second and prints its level (nothing is recorded).
int runMicrophoneProbe(QTextStream &out);
// Runs the lip-sync voice analysis over a 16-bit PCM WAV file and prints the detected speech and vowels.
// With `calibrationWav`, the first five stretches of speech in it are taken as the speaker's a, i, u, e, o.
int runVoiceFile(const QString &wavPath, const QString &calibrationWav, QTextStream &out);

// Loads a VRM, poses it and renders it offscreen to `outPath` (PNG). Poses: "rest" (T-pose),
// "test" (arms down, right forearm forward, head turned, smiling) and "swing" (3 s of hip twisting
// to exercise spring bones; fails if any transform becomes non-finite). Returns 0 on success.
int runRenderTest(const QString &vrmPath, const QString &outPath, const QString &pose, QTextStream &out);

// Checks an extension package as installing it would, down to every checksum, and prints what is in it or
// what is wrong with it. Installs nothing. Returns 0 if it is good.
int runExtensionCheck(const QString &path, QTextStream &out);

// Runs the tracking pipeline `frames` times on a still image and prints the result as JSON.
int runImageTest(const QString &imagePath, int frames, ExecutionDevice device, const QString &modelDir, bool seated,
                 QTextStream &out);
