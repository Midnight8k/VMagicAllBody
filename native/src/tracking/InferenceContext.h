#pragma once

#include <QString>

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace Ort {
struct Env;
struct Session;
}

enum class ExecutionDevice { DirectML, Cpu };

// One loaded ONNX model. Not thread-safe: use from the thread that runs inference.
class OnnxModel
{
public:
    OnnxModel(Ort::Env &env, const QString &path, ExecutionDevice preferred, int cpuThreads);
    ~OnnxModel();
    OnnxModel(const OnnxModel &) = delete;
    OnnxModel &operator=(const OnnxModel &) = delete;

    ExecutionDevice device() const { return m_device; }
    int outputCount() const { return static_cast<int>(m_outputNames.size()); }

    // Runs the model on one NHWC float input of the model's fixed shape and copies the requested
    // outputs (by index) into `outputs`. Returns false and fills `error` on failure.
    bool run(std::span<const float> input, std::span<const int> outputIndices,
             std::vector<std::vector<float>> &outputs, QString *error);

private:
    std::unique_ptr<Ort::Session> m_session;
    ExecutionDevice m_device = ExecutionDevice::Cpu;
    std::string m_inputName;
    std::vector<std::int64_t> m_inputShape;
    std::vector<std::string> m_outputNames;
};

// Owns the ONNX Runtime environment shared by all models.
class InferenceContext
{
public:
    InferenceContext();
    ~InferenceContext();
    InferenceContext(const InferenceContext &) = delete;
    InferenceContext &operator=(const InferenceContext &) = delete;

    // Throws std::runtime_error with a readable message when the model cannot be loaded at all.
    // `cpuThreads` is for a model that runs on the CPU; 0 picks a number that suits a large one. Give a tiny
    // model 1: ONNX Runtime's extra threads keep spinning between frames, which costs far more than they save.
    std::unique_ptr<OnnxModel> load(const QString &path, ExecutionDevice preferred, int cpuThreads = 0);

private:
    std::unique_ptr<Ort::Env> m_env;
};
