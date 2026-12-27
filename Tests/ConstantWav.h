#pragma once

#include <catch2/catch_test_macros.hpp>
#include <juce_audio_formats/juce_audio_formats.h>

#include <memory>

/// 値がずっと同じ WAV（モノラル、32bit float）。スコープを抜けると消える。
/// 音の始まりと終わりの位置を、値だけで確かめられる
class ConstantWav {
public:
  ConstantWav(int numSamples, float value, double sampleRate) {
    juce::AudioBuffer<float> buf(1, numSamples);
    juce::FloatVectorOperations::fill(buf.getWritePointer(0), value,
                                      numSamples);
    std::unique_ptr<juce::OutputStream> stream =
        std::make_unique<juce::FileOutputStream>(temp_.getFile());
    const auto writer = juce::WavAudioFormat().createWriterFor(
        stream,
        juce::AudioFormatWriterOptions{}
            .withSampleRate(sampleRate)
            .withNumChannels(1)
            .withBitsPerSample(32)
            .withSampleFormat(
                juce::AudioFormatWriterOptions::SampleFormat::floatingPoint));
    REQUIRE(writer != nullptr);
    REQUIRE(writer->writeFromAudioSampleBuffer(buf, 0, numSamples));
  }

  juce::File file() const { return temp_.getFile(); }

private:
  juce::TemporaryFile temp_{".wav"};
};
