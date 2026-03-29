#include "Murmur/stl.hpp"
#include "whisper.h"

struct WAVHeader
{
    char     riff[4];
    uint32_t fileSize;
    char     wave[4];

    char     fmt[4];
    uint32_t fmtSize;
    uint16_t audioFormat;
    uint16_t numChannels;
    uint32_t sampleRate;
    uint32_t byteRate;
    uint16_t blockAlign;
    uint16_t bitsPerSample;

    char     data[4];
    uint32_t dataSize;
};

static bool LoadAudioAsMonoF32_16kHz(const std::string& path, std::vector<float>& pcmf32)
{
    std::ifstream file(path, std::ios::binary);
    if (!file)
    {
        std::cerr << "Failed to open audio file: " << path << "\n";
        return false;
    }

    WAVHeader header{};
    file.read(reinterpret_cast<char*>(&header), sizeof(WAVHeader));
    if (!file)
    {
        std::cerr << "Failed to read WAV header\n";
        return false;
    }

    if (std::strncmp(header.riff, "RIFF", 4) != 0 || std::strncmp(header.wave, "WAVE", 4) != 0)
    {
        std::cerr << "Invalid WAV file\n";
        return false;
    }

    if (std::strncmp(header.fmt, "fmt ", 4) != 0 || std::strncmp(header.data, "data", 4) != 0)
    {
        std::cerr << "Unsupported WAV layout. Use a simple PCM WAV file.\n";
        return false;
    }

    if (header.audioFormat != 1)
    {
        std::cerr << "Only PCM WAV is supported\n";
        return false;
    }

    if (header.bitsPerSample != 16)
    {
        std::cerr << "Only 16-bit WAV is supported\n";
        return false;
    }

    if (header.sampleRate != 16000)
    {
        std::cerr << "Expected 16 kHz WAV. Resample first.\n";
        return false;
    }

    const int bytesPerSample = header.bitsPerSample / 8;
    const int totalSamples   = static_cast<int>(header.dataSize / bytesPerSample);

    std::vector<int16_t> pcm16(totalSamples);
    file.read(reinterpret_cast<char*>(pcm16.data()), header.dataSize);
    if (!file)
    {
        std::cerr << "Failed to read WAV samples\n";
        return false;
    }

    pcmf32.clear();

    if (header.numChannels == 1)
    {
        pcmf32.reserve(totalSamples);
        for (int i = 0; i < totalSamples; ++i)
        {
            pcmf32.push_back(static_cast<float>(pcm16[i]) / 32768.0f);
        }
    }
    else if (header.numChannels == 2)
    {
        pcmf32.reserve(totalSamples / 2);
        for (int i = 0; i + 1 < totalSamples; i += 2)
        {
            const float left  = static_cast<float>(pcm16[i]) / 32768.0f;
            const float right = static_cast<float>(pcm16[i + 1]) / 32768.0f;
            pcmf32.push_back(0.5f * (left + right));
        }
    }
    else
    {
        std::cerr << "Unsupported channel count: " << header.numChannels << "\n";
        return false;
    }

    return true;
}

static bool WriteTranscriptToFile(whisper_context* ctx, const std::string& outputPath)
{
    std::ofstream out(outputPath);
    if (!out)
    {
        std::cerr << "Failed to open output file: " << outputPath << "\n";
        return false;
    }

    const int segmentCount = whisper_full_n_segments(ctx);
    for (int i = 0; i < segmentCount; ++i)
    {
        const int64_t t0   = whisper_full_get_segment_t0(ctx, i);
        const int64_t t1   = whisper_full_get_segment_t1(ctx, i);
        const char*   text = whisper_full_get_segment_text(ctx, i);

        out << "[" << t0 * 10 << " ms -> " << t1 * 10 << " ms] " << text << "\n";
    }

    return true;
}

int main(int argc, char** argv)
{
    if (argc < 4)
    {
        std::cerr << "Usage: transcribe_app <model.bin> <audio.wav> <output.txt>\n";
        std::cerr << "Example: transcribe_app models/ggml-base.en.bin audio.wav transcript.txt\n";
        return 1;
    }

    const std::string modelPath  = argv[1];
    const std::string audioPath  = argv[2];
    const std::string outputPath = argv[3];

    std::vector<float> pcmf32;
    if (!LoadAudioAsMonoF32_16kHz(audioPath, pcmf32))
    {
        return 2;
    }

    whisper_context_params cparams = whisper_context_default_params();
    whisper_context*       ctx     = whisper_init_from_file_with_params(modelPath.c_str(), cparams);
    if (ctx == nullptr)
    {
        std::cerr << "Failed to load whisper model: " << modelPath << "\n";
        return 3;
    }

    whisper_full_params params = whisper_full_default_params(WHISPER_SAMPLING_GREEDY);
    params.n_threads           = 8;
    params.print_progress      = false;
    params.print_realtime      = false;
    params.print_timestamps    = false;
    params.translate           = false;
    params.no_timestamps       = false;

    const int result = whisper_full(ctx, params, pcmf32.data(), static_cast<int>(pcmf32.size()));
    if (result != 0)
    {
        std::cerr << "Transcription failed\n";
        whisper_free(ctx);
        return 4;
    }

    if (!WriteTranscriptToFile(ctx, outputPath))
    {
        whisper_free(ctx);
        return 5;
    }

    std::cout << "Transcript written to: " << outputPath << "\n";
    whisper_free(ctx);
    return 0;
}
