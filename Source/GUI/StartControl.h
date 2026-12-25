#pragma once

#include "CustomSliderLAF.h"
#include "UIConstants.h"

#include <juce_gui_basics/juce_gui_basics.h>

/// 開始位置のスライダー（Sub の開始位相 / Click・Direct のサンプル開始位置）。
/// パネルの見出し行の右側に置く
struct StartControl {
  juce::Label label;
  CustomSlider slider;

  void setup(const juce::String &text, juce::Colour arc) {
    label.setText(text, juce::dontSendNotification);
    label.setFont(juce::Font(juce::FontOptions(UIConstants::fontSizeSmall)));
    label.setColour(juce::Label::textColourId, UIConstants::Colours::labelText);
    label.setJustificationType(juce::Justification::centredRight);

    slider.setSliderStyle(juce::Slider::LinearHorizontal);
    slider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 46, 16);
    slider.setColour(juce::Slider::backgroundColourId,
                     UIConstants::Colours::waveformBg);
    slider.setColour(juce::Slider::trackColourId, arc.withAlpha(0.45f));
    slider.setColour(juce::Slider::thumbColourId, arc);
    slider.setColour(juce::Slider::textBoxTextColourId,
                     juce::Colours::white.withAlpha(0.90f));
    slider.setColour(juce::Slider::textBoxBackgroundColourId,
                     UIConstants::Colours::waveformBg);
    slider.setColour(juce::Slider::textBoxOutlineColourId,
                     juce::Colours::transparentBlack);
    slider.setDoubleClickReturnValue(true, 0.0);
  }

  /// サンプルの開始位置（ms）用の範囲と表示。Click / Direct 共通
  void setSampleStartRange() {
    slider.setRange(0.0, 20.0, 0.1);
    slider.textFromValueFunction = [](double v) {
      return juce::String(v, 1) + " ms";
    };
    slider.updateText();
  }

  void setVisible(bool visible) {
    label.setVisible(visible);
    slider.setVisible(visible);
  }

  /// @param panel パネル全体の範囲（中央の見出しに重ならない右側を使う）
  void layout(juce::Rectangle<int> panel) {
    constexpr int titleHalfWidth = 30;
    constexpr int labelWidth = 34;
    auto row = panel.reduced(UIConstants::panelPadding)
                   .removeFromTop(UIConstants::labelHeight);
    row.setLeft(panel.getCentreX() + titleHalfWidth);
    label.setBounds(row.removeFromLeft(labelWidth));
    slider.setBounds(row);
  }
};
