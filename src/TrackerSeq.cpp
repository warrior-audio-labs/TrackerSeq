#include "plugin.hpp"
#include <array>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <vector>
#include <string>
#include <fstream>
#include <chrono>
#include <cstdlib>
#include <functional>

static std::string noteName(int midi) {
	midi = clamp(midi, 0, 127);
	static const char* names[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
	int octave = (midi / 12) - 1;
	int note = midi % 12;
	return std::string(names[note]) + std::to_string(octave) + " (" + std::to_string(midi) + ")";
}

static const std::vector<std::string>& scaleNames() {
	static const std::vector<std::string> names = {
		"Chromatic",
		"Major",
		"Minor",
		"Minor Pentatonic",
		"Major Pentatonic",
		"Dorian",
		"Mixolydian",
		"Harmonic Minor",
		"C Minor Pentatonic"
	};
	return names;
}

static std::vector<int> scaleIntervals(int scaleIndex) {
	switch (scaleIndex) {
		case 0: return {0,1,2,3,4,5,6,7,8,9,10,11};
		case 1: return {0,2,4,5,7,9,11};
		case 2: return {0,2,3,5,7,8,10};
		case 3: return {0,3,5,7,10};
		case 4: return {0,2,4,7,9};
		case 5: return {0,2,3,5,7,9,10};
		case 6: return {0,2,4,5,7,9,10};
		case 7: return {0,2,3,5,7,8,11};
		case 8: return {0,3,5,7,10}; // C minor pentatonic intervals; root forced to C
		default: return {0,1,2,3,4,5,6,7,8,9,10,11};
	}
}

static void trackerSeqLog(const std::string& msg) {
	// Debug logging is opt-in to avoid unnecessary disk writes during normal use.
	if (!std::getenv("TRACKER_SEQ_DEBUG")) return;
	static std::mutex logMutex;
	static bool first = true;
	std::lock_guard<std::mutex> lock(logMutex);
	const char* home = std::getenv("HOME");
	std::string path = home ? (std::string(home) + "/Documents/tracker-seq-debug.log") : "/tmp/tracker-seq-debug.log";
	std::ofstream f(path, std::ios::app);
	if (!f.good()) return;
	if (first) {
		f << "=== Tracker Seq debug log ===\n";
		first = false;
	}
	f << msg << "\n";
}

static int quantizeNoteToScale(int midi, int scaleIndex, int root) {
	midi = clamp(midi, 0, 127);
	root = clamp(root, 0, 11);
	auto intervals = scaleIntervals(scaleIndex);
	if (scaleIndex == 8) root = 0; // C minor pentatonic preset
	int best = midi;
	int bestDist = 999;
	for (int octave = -1; octave <= 11; octave++) {
		for (int iv : intervals) {
			int cand = octave * 12 + root + iv;
			if (cand < 0 || cand > 127) continue;
			int dist = std::abs(cand - midi);
			if (dist < bestDist) {
				bestDist = dist;
				best = cand;
			}
		}
	}
	return clamp(best, 0, 127);
}

enum TrigCondition : int {
	COND_ALWAYS = 0,
	COND_1_2,
	COND_2_2,
	COND_1_4,
	COND_2_4,
	COND_3_4,
	COND_4_4,
	COND_FILL,
	COND_NOT_FILL,
	COND_PRE,
	COND_NOT_PRE,
	COND_1ST,
	COND_NOT_1ST,
	COND_NEI,
	COND_NOT_NEI,
	COND_COUNT
};

static const char* trigConditionName(int c) {
	switch (clamp(c, 0, COND_COUNT - 1)) {
		case COND_ALWAYS: return "Always";
		case COND_1_2: return "1:2";
		case COND_2_2: return "2:2";
		case COND_1_4: return "1:4";
		case COND_2_4: return "2:4";
		case COND_3_4: return "3:4";
		case COND_4_4: return "4:4";
		case COND_FILL: return "Fill";
		case COND_NOT_FILL: return "Not Fill";
		case COND_PRE: return "Pre";
		case COND_NOT_PRE: return "Not Pre";
		case COND_1ST: return "1st";
		case COND_NOT_1ST: return "Not 1st";
		case COND_NEI: return "Nei";
		case COND_NOT_NEI: return "Not Nei";
		default: return "Always";
	}
}

struct TrackerStep {
	int note = 60;        // MIDI note 0-127
	bool gate = false;
	int velocity = 100;   // 0-127
	int probability = 100; // 0-100%
	int ratchet = 1;      // 1-8 repeats per step
	int nudge = 0;        // -12..+12 (micro-timing units)
	bool accent = false;
	int gateLength = 0;   // 0 = use global Gate Length %, otherwise hundredths of a step (100 = 1 step, up to 6400 = 64 steps)
	int condition = COND_ALWAYS;
};

struct TrackerTrack {
	std::array<TrackerStep, 64> steps{};
};

struct TrackerPattern {
	std::array<TrackerTrack, 4> tracks{};
	int length = 16;
};

static float sanitizeTracker(float x) {
	return std::isfinite(x) ? x : 0.f;
}

struct NoteParamQuantity : ParamQuantity {
	std::string getDisplayValueString() override {
		int v = (int)std::round(sanitizeTracker(getValue()));
		return noteName(v);
	}
};

struct TrigConditionParamQuantity : ParamQuantity {
	std::string getDisplayValueString() override {
		int v = (int)std::round(sanitizeTracker(getValue()));
		return trigConditionName(v);
	}
};

// Per-step gate length in hundredths of a step. 0 means "use global Gate
// Length %". Legacy values 1-100 keep identical durations (50 = 0.50 steps).
struct StepGateLengthQuantity : ParamQuantity {
	float getDisplayValue() override {
		return sanitizeTracker(getValue()) / 100.f;
	}
	void setDisplayValue(float displayValue) override {
		setValue(clamp(displayValue * 100.f, 0.f, 6400.f));
	}
	std::string getUnit() override {
		return " steps";
	}
	int getDisplayPrecision() override {
		return 2;
	}
	std::string getDisplayValueString() override {
		float v = sanitizeTracker(getValue());
		if (v < 0.5f)
			return "Use global Gate Length";
		return string::f("%.2f", v / 100.f);
	}
	void setDisplayValueString(std::string s) override {
		std::string t;
		for (char c : s) {
			if (c == ' ' || c == '\t')
				continue;
			t += (char) std::tolower((unsigned char) c);
		}
		if (t.find("global") != std::string::npos) {
			setValue(0.f);
			return;
		}
		char* endPtr = NULL;
		float f = std::strtof(t.c_str(), &endPtr);
		if (endPtr != t.c_str())
			setDisplayValue(f);
	}
};

struct TrackerSeq : Module {
	enum ParamId {
		CLOCK_SOURCE_PARAM,
		BPM_PARAM,
		RUN_PARAM,
		RESET_PARAM,
		CLOCK_DIVISION_PARAM,
		EXT_CLOCK_RES_PARAM,
		GATE_LENGTH_PARAM,
		PATTERN_PARAM,
		LENGTH_PARAM,
		EDIT_TRACK_PARAM,
		EDIT_STEP_PARAM,
		EDIT_BAR_PARAM,
		NOTE_PARAM,
		GATE_PARAM,
		VELOCITY_PARAM,
		PROBABILITY_PARAM,
		RANDOMNESS_PARAM,
		QUANTIZE_PARAM,
		SCALE_PARAM,
		ROOT_PARAM,
		FIXED_VELOCITY_PARAM,
		FIXED_VELOCITY_MODE_PARAM,
		POST_SCALE_PARAM,
		RATCHET_PARAM,
		NUDGE_PARAM,
		ACCENT_PARAM,
		SWING_PARAM,
		TRANSPOSE_PARAM,
		TRANSPOSE_UNIT_PARAM,
		APPLY_TRANSPOSE_PARAM,
		APPLY_TRANSPOSE_PATTERN_PARAM,
		TRANSPOSE_TARGET_PARAM,
		STEP_GATE_LENGTH_PARAM,
		CONDITION_PARAM,
		TRACK1_MUTE_PARAM,
		TRACK2_MUTE_PARAM,
		TRACK3_MUTE_PARAM,
		TRACK4_MUTE_PARAM,
		TRACK1_SOLO_PARAM,
		TRACK2_SOLO_PARAM,
		TRACK3_SOLO_PARAM,
		TRACK4_SOLO_PARAM,
		ENUMS(STEP_GATE_BUTTON_PARAM, 16),
		PARAMS_LEN
	};
	enum InputId {
		CLOCK_INPUT,
		RESET_INPUT,
		RUN_INPUT,
		NOTE_CV_INPUT,
		GATE_CV_INPUT,
		PROBABILITY_CV_INPUT,
		RATCHET_CV_INPUT,
		NUDGE_CV_INPUT,
		GATE_LENGTH_CV_INPUT,
		FILL_CV_INPUT,
		CONDITION_CV_INPUT,
		RANDOMNESS_CV_INPUT,
		MUTATE_TRIGGER_INPUT,
		VELOCITY_CV_INPUT,
		PATTERN_ADVANCE_TRIGGER_INPUT,
		LENGTH_CV_INPUT,
		SWING_CV_INPUT,
		INPUTS_LEN
	};
	enum OutputId {
		TRACK1_PITCH_OUTPUT,
		TRACK1_GATE_OUTPUT,
		TRACK1_VEL_OUTPUT,
		TRACK2_PITCH_OUTPUT,
		TRACK2_GATE_OUTPUT,
		TRACK2_VEL_OUTPUT,
		TRACK3_PITCH_OUTPUT,
		TRACK3_GATE_OUTPUT,
		TRACK3_VEL_OUTPUT,
		TRACK4_PITCH_OUTPUT,
		TRACK4_GATE_OUTPUT,
		TRACK4_VEL_OUTPUT,
		EOP_OUTPUT,
		RUN_OUTPUT,
		STEP_OUTPUT,
		CLOCK_OUT_OUTPUT,
		OUTPUTS_LEN
	};
	enum LightId {
		RUN_LIGHT,
		LIGHTS_LEN
	};

	std::array<TrackerPattern, 16> patterns{};
	int playStep = -1; // -1 means before first step
	dsp::SchmittTrigger clockTrigger;
	dsp::SchmittTrigger resetButtonTrigger;
	dsp::SchmittTrigger resetInputTrigger;
	dsp::SchmittTrigger runInputTrigger;
	dsp::SchmittTrigger fixedVelocityTrigger;
	dsp::SchmittTrigger postScaleTrigger;
	dsp::SchmittTrigger applyTransposeTrigger;
	dsp::SchmittTrigger applyTransposePatternTrigger;
	dsp::SchmittTrigger mutateTrigger;
	dsp::SchmittTrigger patternAdvanceTrigger;
	dsp::PulseGenerator eopPulse;
	dsp::PulseGenerator stepPulse;
	dsp::PulseGenerator clockOutPulse;
	std::recursive_mutex dataMutex;

	static TrackerPattern& clipboardPattern() {
		static TrackerPattern p;
		return p;
	}
	static bool& clipboardHasPattern() {
		static bool v = false;
		return v;
	}
	static TrackerTrack& clipboardTrack() {
		static TrackerTrack t;
		return t;
	}
	static bool& clipboardHasTrack() {
		static bool v = false;
		return v;
	}
	static std::array<TrackerStep, 16>& clipboardBar() {
		static std::array<TrackerStep, 16> b{};
		return b;
	}
	static bool& clipboardHasBar() {
		static bool v = false;
		return v;
	}
	static std::array<std::array<TrackerStep, 16>, 4>& clipboardAllTracksBar() {
		static std::array<std::array<TrackerStep, 16>, 4> b{};
		return b;
	}
	static bool& clipboardHasAllTracksBar() {
		static bool v = false;
		return v;
	}
	static TrackerStep& clipboardStep() {
		static TrackerStep s;
		return s;
	}
	static bool& clipboardHasStep() {
		static bool v = false;
		return v;
	}

	double phase = 0.0;
	int extClockCount = 0;
	std::array<int, 4> gateSamplesRemaining{};
	std::array<int, 4> ratchetsLeft{};
	std::array<int, 4> ratchetIntervalSamples{};
	std::array<int, 4> ratchetGateSamples{};
	std::array<int, 4> ratchetCountdown{};
	std::array<int, 4> nudgeDelaySamples{};
	// Multi-step note hold state (per-step gate length above 1.00 step)
	std::array<int, 4> longNoteSamplesRemaining{};
	std::array<int, 4> heldPitchMidi{{60, 60, 60, 60}};
	std::array<int, 4> latchedVelocity{{100, 100, 100, 100}};
	int patternAdvanceOffset = 0;
	int heldLengthSteps = 16;
	int pendingStepTrigger = 0; // countdown for swing-delayed step
	float lastStepSeconds = 0.125f; // default 120 BPM 1/16
	double samplesSinceLastStep = 0.0;
	bool debugLoggedStart = false;
	bool lastRunningDebug = false;
	int debugStepLogCount = 0;
	int loopCount = 0;
	std::array<std::array<bool, 64>, 4> lastStepPlayed{};

	void pushHistory(const std::string& name, const std::function<void()>& fn) {
		// Capture full module state (params + data) so undo/redo works for context-menu edits.
		json_t* oldJ = toJson();
		fn();
		json_t* newJ = toJson();
		if (json_equal(oldJ, newJ)) {
			json_decref(oldJ);
			json_decref(newJ);
			return;
		}
		auto* h = new history::ModuleChange;
		h->moduleId = id;
		h->name = name;
		h->oldModuleJ = oldJ;
		h->newModuleJ = newJ;
		APP->history->push(h);
	}

	int lastEditTrack = -1;
	int lastEditStep = -1;
	int lastEditPattern = -1;
	int lastLengthParam = -1;
	int lastPatternIndexForLength = -1;
	int lastNoteParam = -1;
	int lastGateParam = -1;
	int lastVelocityParam = -1;
	int lastProbabilityParam = -1;
	int lastRatchetParam = -999;
	int lastNudgeParam = -999;
	int lastAccentParam = -1;
	int lastStepGateLengthParam = -1;
	int lastConditionParam = -1;
	int lastBarParam = -1;
	std::array<int, 16> lastStepGateButtons{};
	bool suppressStepGateButtonApply = false;
	int lastClockSource = -1;
	int lastClockDivision = -1;
	int lastExtClockRes = -1;


	// Spoken step position (Dec 2026): the stored value stays the global
	// step 1-64; the display speaks the step within its bar plus the bar
	// number, e.g. global 34 speaks as "2, Bar 3" ("Step 2 Bar 3" typed
	// entry is parsed back to the global value, as is a plain number).
	struct StepBarQuantity : ParamQuantity {
		std::string getDisplayValueString() override {
			int g = (int) std::round(getValue());
			g = g < 1 ? 1 : (g > 64 ? 64 : g);
			return string::f("%d, Bar %d", (g - 1) % 16 + 1, (g - 1) / 16 + 1);
		}
		void setDisplayValueString(std::string s) override {
			std::string low = s;
			for (char& c : low) if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
			int nums[4]; int poss[4]; int n = 0;
			for (size_t i = 0; i < low.size() && n < 4;) {
				if (low[i] >= '0' && low[i] <= '9') {
					int v = 0; size_t start = i;
					while (i < low.size() && low[i] >= '0' && low[i] <= '9') { v = v * 10 + (low[i] - '0'); i++; }
					nums[n] = v; poss[n] = (int) start; n++;
				} else i++;
			}
			if (n == 0) return;
			int global;
			if (n >= 2) {
				size_t barPos = low.find("bar");
				int barIdx = -1;
				if (barPos != std::string::npos) {
					for (int i = 0; i < n; i++) if (poss[i] > (int) barPos) { barIdx = i; break; }
					if (barIdx < 0) barIdx = n - 1;
				} else barIdx = 1;
				int stepIdx = (barIdx == 0) ? 1 : 0;
				int bar = nums[barIdx] < 1 ? 1 : (nums[barIdx] > 4 ? 4 : nums[barIdx]);
				int step = nums[stepIdx] < 1 ? 1 : (nums[stepIdx] > 16 ? 16 : nums[stepIdx]);
				global = (bar - 1) * 16 + step;
			} else {
				global = nums[0] < 1 ? 1 : (nums[0] > 64 ? 64 : nums[0]);
			}
			setValue((float) global);
		}
	};

	TrackerSeq() {
		config(PARAMS_LEN, INPUTS_LEN, OUTPUTS_LEN, LIGHTS_LEN);

		configSwitch(CLOCK_SOURCE_PARAM, 0.f, 1.f, 0.f, "Clock Source", {"Internal", "External"});
		configParam(BPM_PARAM, 20.f, 300.f, 120.f, "BPM");
		configSwitch(RUN_PARAM, 0.f, 1.f, 0.f, "Run", {"Off", "On"});
		configButton(RESET_PARAM, "Reset");
		configSwitch(CLOCK_DIVISION_PARAM, 0.f, 3.f, 2.f, "Clock Division", {"1/4", "1/8", "1/16", "1/32"});
		configSwitch(EXT_CLOCK_RES_PARAM, 0.f, 5.f, 2.f, "External Clock Resolution", {
			"1/4 note per pulse",
			"1/8 note per pulse",
			"1/16 note per pulse",
			"1/32 note per pulse",
			"24 PPQN (MIDI)",
			"48 PPQN"
		});
		configParam(GATE_LENGTH_PARAM, 1.f, 100.f, 50.f, "Global gate length", "%");

		configParam(PATTERN_PARAM, 1.f, 16.f, 1.f, "Pattern");
		paramQuantities[PATTERN_PARAM]->snapEnabled = true;
		configParam(LENGTH_PARAM, 1.f, 64.f, 16.f, "Pattern length");
		paramQuantities[LENGTH_PARAM]->snapEnabled = true;

		configParam(EDIT_TRACK_PARAM, 1.f, 4.f, 1.f, "Edit Track");
		paramQuantities[EDIT_TRACK_PARAM]->snapEnabled = true;
		configParam<StepBarQuantity>(EDIT_STEP_PARAM, 1.f, 64.f, 1.f, "Edit Step");
		paramQuantities[EDIT_STEP_PARAM]->snapEnabled = true;
		configParam(EDIT_BAR_PARAM, 1.f, 4.f, 1.f, "Edit Bar");
		paramQuantities[EDIT_BAR_PARAM]->snapEnabled = true;
		configParam<NoteParamQuantity>(NOTE_PARAM, 0.f, 127.f, 60.f, "Selected step note");
		paramQuantities[NOTE_PARAM]->snapEnabled = true;
		configSwitch(GATE_PARAM, 0.f, 1.f, 0.f, "Selected step gate", {"Off", "On"});
		configParam(VELOCITY_PARAM, 0.f, 127.f, 100.f, "Selected step velocity");
		paramQuantities[VELOCITY_PARAM]->snapEnabled = true;
		configParam(PROBABILITY_PARAM, 0.f, 100.f, 100.f, "Selected step probability", "%");
		paramQuantities[PROBABILITY_PARAM]->snapEnabled = true;
		configParam(RANDOMNESS_PARAM, 0.f, 100.f, 0.f, "Randomness", "%");
		paramQuantities[RANDOMNESS_PARAM]->snapEnabled = true;
		configSwitch(QUANTIZE_PARAM, 0.f, 1.f, 0.f, "Quantize", {"Off", "On"});
		configSwitch(SCALE_PARAM, 0.f, 8.f, 3.f, "Scale", {
			"Chromatic", "Major", "Minor", "Minor Pentatonic", "Major Pentatonic", "Dorian", "Mixolydian", "Harmonic Minor", "C Minor Pentatonic"
		});
		configSwitch(ROOT_PARAM, 0.f, 11.f, 0.f, "Root", {"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"});
		configButton(FIXED_VELOCITY_PARAM, "Fixed Velocity (127)");
		configSwitch(FIXED_VELOCITY_MODE_PARAM, 0.f, 1.f, 0.f, "Fixed Velocity Mode", {"Output only", "Stored notes"});
		configButton(POST_SCALE_PARAM, "Post Scale (selected track)");
		configParam(RATCHET_PARAM, 1.f, 8.f, 1.f, "Selected step ratchet");
		paramQuantities[RATCHET_PARAM]->snapEnabled = true;
		configParam(NUDGE_PARAM, -12.f, 12.f, 0.f, "Selected step micro-timing nudge");
		paramQuantities[NUDGE_PARAM]->snapEnabled = true;
		configSwitch(ACCENT_PARAM, 0.f, 1.f, 0.f, "Selected step accent", {"Off", "On"});
		configParam(SWING_PARAM, 0.f, 100.f, 0.f, "Swing", "%");
		paramQuantities[SWING_PARAM]->snapEnabled = true;
		configParam(TRANSPOSE_PARAM, -24.f, 24.f, 0.f, "Transpose Amount");
		paramQuantities[TRANSPOSE_PARAM]->snapEnabled = true;
		configSwitch(TRANSPOSE_UNIT_PARAM, 0.f, 1.f, 0.f, "Transpose Unit", {"Semitones", "Octaves"});
		configButton(APPLY_TRANSPOSE_PARAM, "Apply Transpose to target");
		configButton(APPLY_TRANSPOSE_PATTERN_PARAM, "Apply Transpose to pattern");
		configSwitch(TRANSPOSE_TARGET_PARAM, 0.f, 3.f, 1.f, "Transpose Target", {"Step", "Bar", "Track", "Pattern"});
		configParam<StepGateLengthQuantity>(STEP_GATE_LENGTH_PARAM, 0.f, 6400.f, 0.f, "Selected step gate length");
		paramQuantities[STEP_GATE_LENGTH_PARAM]->snapEnabled = true;
		for (int i = 0; i < 16; i++) {
			configSwitch(STEP_GATE_BUTTON_PARAM + i, 0.f, 1.f, 0.f, string::f("Bar step %d gate", i + 1), {"Off", "On"});
		}
		configParam<TrigConditionParamQuantity>(CONDITION_PARAM, 0.f, (float)(COND_COUNT - 1), 0.f, "Selected step condition");
		paramQuantities[CONDITION_PARAM]->snapEnabled = true;
		configSwitch(TRACK1_MUTE_PARAM, 0.f, 1.f, 1.f, "Track 1 Mute", {"Off", "On"});
		configSwitch(TRACK2_MUTE_PARAM, 0.f, 1.f, 1.f, "Track 2 Mute", {"Off", "On"});
		configSwitch(TRACK3_MUTE_PARAM, 0.f, 1.f, 1.f, "Track 3 Mute", {"Off", "On"});
		configSwitch(TRACK4_MUTE_PARAM, 0.f, 1.f, 1.f, "Track 4 Mute", {"Off", "On"});
		configSwitch(TRACK1_SOLO_PARAM, 0.f, 1.f, 0.f, "Track 1 Solo", {"Off", "On"});
		configSwitch(TRACK2_SOLO_PARAM, 0.f, 1.f, 0.f, "Track 2 Solo", {"Off", "On"});
		configSwitch(TRACK3_SOLO_PARAM, 0.f, 1.f, 0.f, "Track 3 Solo", {"Off", "On"});
		configSwitch(TRACK4_SOLO_PARAM, 0.f, 1.f, 0.f, "Track 4 Solo", {"Off", "On"});

		configInput(CLOCK_INPUT, "Clock");
		configInput(RESET_INPUT, "Reset");
		configInput(RUN_INPUT, "Run");
		configInput(NOTE_CV_INPUT, "Note CV");
		configInput(GATE_CV_INPUT, "Gate CV");
		configInput(PROBABILITY_CV_INPUT, "Probability CV");
		configInput(RATCHET_CV_INPUT, "Ratchet CV (1V per +1 repeat)");
		configInput(NUDGE_CV_INPUT, "Nudge CV (0V = no change, +/-10V = +/-12)");
		configInput(GATE_LENGTH_CV_INPUT, "Gate Length CV (0-10V adds 0-100%)");
		configInput(FILL_CV_INPUT, "Fill CV");
		configInput(CONDITION_CV_INPUT, "Condition CV");
		configInput(RANDOMNESS_CV_INPUT, "Randomness CV (0-10V adds 0-100%)");
		configInput(MUTATE_TRIGGER_INPUT, "Mutate bar trigger");
		configInput(VELOCITY_CV_INPUT, "Velocity CV (0-10V adds 0-127)");
		configInput(PATTERN_ADVANCE_TRIGGER_INPUT, "Pattern advance trigger");
		configInput(LENGTH_CV_INPUT, "Length CV (+/-10V adds -63 to +63 steps)");
		configInput(SWING_CV_INPUT, "Swing CV (0-10V adds 0-100%)");

		configOutput(TRACK1_PITCH_OUTPUT, "Track 1 Pitch CV");
		configOutput(TRACK1_GATE_OUTPUT, "Track 1 Gate");
		configOutput(TRACK1_VEL_OUTPUT, "Track 1 Velocity CV");
		configOutput(TRACK2_PITCH_OUTPUT, "Track 2 Pitch CV");
		configOutput(TRACK2_GATE_OUTPUT, "Track 2 Gate");
		configOutput(TRACK2_VEL_OUTPUT, "Track 2 Velocity CV");
		configOutput(TRACK3_PITCH_OUTPUT, "Track 3 Pitch CV");
		configOutput(TRACK3_GATE_OUTPUT, "Track 3 Gate");
		configOutput(TRACK3_VEL_OUTPUT, "Track 3 Velocity CV");
		configOutput(TRACK4_PITCH_OUTPUT, "Track 4 Pitch CV");
		configOutput(TRACK4_GATE_OUTPUT, "Track 4 Gate");
		configOutput(TRACK4_VEL_OUTPUT, "Track 4 Velocity CV");
		configOutput(EOP_OUTPUT, "End of Pattern");
		configOutput(RUN_OUTPUT, "Run Gate");
		configOutput(STEP_OUTPUT, "Step Trigger");
		configOutput(CLOCK_OUT_OUTPUT, "Clock Out");
	}

	int currentPatternIndex() {
		int base = clamp((int)std::round(sanitizeTracker(params[PATTERN_PARAM].getValue())) - 1, 0, 15);
		int off = ((patternAdvanceOffset % 16) + 16) % 16;
		return (base + off) % 16;
	}

	// Spoken status for the read-only status text field (widget step only).
	std::string getStatusText() {
		static const char* noteNames[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
		int pat = clamp((int) std::round(sanitizeTracker(params[PATTERN_PARAM].getValue())), 1, 16);
		int trk = clamp((int) std::round(sanitizeTracker(params[EDIT_TRACK_PARAM].getValue())), 1, 4);
		int stepGlobal = clamp((int) std::round(sanitizeTracker(params[EDIT_STEP_PARAM].getValue())), 1, 64);
		int bar = (stepGlobal - 1) / 16 + 1;
		int step = (stepGlobal - 1) % 16 + 1;
		int len = clamp((int) std::round(sanitizeTracker(params[LENGTH_PARAM].getValue())), 1, 64);
		int midi = clamp((int) std::round(sanitizeTracker(params[NOTE_PARAM].getValue())), 0, 127);
		return string::f("Pattern %d Track %d Step %d Bar %d Length %d Note %s%d", pat, trk, step, bar, len, noteNames[midi % 12], midi / 12 - 1);
	}

	int computeEffectiveLength() {
		int base = clamp(currentPattern().length, 1, 64);
		if (inputs[LENGTH_CV_INPUT].isConnected()) {
			float v = clamp(sanitizeTracker(inputs[LENGTH_CV_INPUT].getVoltage()) / 10.f, -1.f, 1.f);
			base += (int)std::round(v * 63.f);
		}
		return clamp(base, 1, 64);
	}

	TrackerPattern& currentPattern() {
		return patterns[currentPatternIndex()];
	}

	int currentLength() {
		return clamp(currentPattern().length, 1, 64);
	}

	void syncPatternLengthParam() {
		int pattern = currentPatternIndex();
		int lengthParam = clamp((int)std::round(params[LENGTH_PARAM].getValue()), 1, 64);
		if (pattern != lastPatternIndexForLength) {
			// Pattern changed: load stored length into param.
			int stored = clamp(currentPattern().length, 1, 64);
			params[LENGTH_PARAM].setValue((float)stored);
			lastLengthParam = stored;
			lastPatternIndexForLength = pattern;
			loopCount = 0;
			for (auto& t : lastStepPlayed) t.fill(false);
			return;
		}
		if (lengthParam != lastLengthParam) {
			currentPattern().length = lengthParam;
			lastLengthParam = lengthParam;
		}
		// Keep in sync if something else changed it.
		currentPattern().length = clamp((int)std::round(params[LENGTH_PARAM].getValue()), 1, 64);
	}

	static float divisionBeats(int divIndex) {
		// 1/4, 1/8, 1/16, 1/32 in quarter-note beats
		switch (divIndex) {
			case 0: return 1.0f;
			case 1: return 0.5f;
			case 2: return 0.25f;
			default: return 0.125f;
		}
	}

	static int pulsesPerStepFromExternal(int extResIndex, int divIndex) {
		// Convert external pulse resolution into "pulses per selected step division".
		// external resolutions: 1/4,1/8,1/16,1/32,24PPQN,48PPQN
		// division: 1/4,1/8,1/16,1/32
		// We'll count pulses as 24PPQN-like base units to support MIDI clock.
		// baseUnitsPerPulse:
		int baseUnitsPerPulse = 6; // default 1/16 note = 6 pulses at 24PPQN
		switch (extResIndex) {
			case 0: baseUnitsPerPulse = 24; break; // 1/4
			case 1: baseUnitsPerPulse = 12; break; // 1/8
			case 2: baseUnitsPerPulse = 6;  break; // 1/16
			case 3: baseUnitsPerPulse = 3;  break; // 1/32
			case 4: baseUnitsPerPulse = 1;  break; // 24 PPQN
			case 5: baseUnitsPerPulse = 1;  break; // 48 PPQN (2 pulses per 24PPQN unit) handled below
			default: baseUnitsPerPulse = 6; break;
		}
		int baseUnitsPerStep = 6;
		switch (divIndex) {
			case 0: baseUnitsPerStep = 24; break;
			case 1: baseUnitsPerStep = 12; break;
			case 2: baseUnitsPerStep = 6;  break;
			default: baseUnitsPerStep = 3; break;
		}
		// For 48 PPQN, pulse is half of a 24PPQN unit.
		if (extResIndex == 5) {
			// 48 PPQN: 0.5 base units per pulse. Step units *2 in pulse domain.
			int pulses = baseUnitsPerStep * 2;
			return std::max(1, pulses);
		}
		// pulses needed = stepUnits / pulseUnits
		// Use integer arithmetic with ceiling to avoid zero.
		int pulses = (baseUnitsPerStep + baseUnitsPerPulse - 1) / baseUnitsPerPulse;
		return std::max(1, pulses);
	}

	void resetPlayhead() {
		playStep = -1;
		phase = 0.0;
		extClockCount = 0;
		gateSamplesRemaining.fill(0);
		ratchetsLeft.fill(0);
		ratchetIntervalSamples.fill(0);
		ratchetGateSamples.fill(0);
		ratchetCountdown.fill(0);
		nudgeDelaySamples.fill(0);
		longNoteSamplesRemaining.fill(0);
		for (int t = 0; t < 4; t++) {
			const TrackerStep& s0 = currentPattern().tracks[t].steps[0];
			int v = clamp(s0.velocity, 0, 127);
			if (s0.accent)
				v = clamp(v + 30, 0, 127);
			latchedVelocity[t] = v;
			heldPitchMidi[t] = clamp(s0.note, 0, 127);
		}
		pendingStepTrigger = 0;
		eopPulse.reset();
		stepPulse.reset();
		clockOutPulse.reset();
		samplesSinceLastStep = 0.0;
		loopCount = 0;
		for (auto& t : lastStepPlayed) t.fill(false);
	}

	void resetRuntimeState() {
		resetPlayhead();
		lastEditTrack = -1;
		lastEditStep = -1;
		lastEditPattern = -1;
		lastLengthParam = -1;
		lastPatternIndexForLength = -1;
		lastNoteParam = -1;
		lastGateParam = -1;
		lastVelocityParam = -1;
		lastProbabilityParam = -1;
		lastRatchetParam = -999;
		lastNudgeParam = -999;
		lastAccentParam = -1;
		lastStepGateLengthParam = -1;
		lastConditionParam = -1;
		lastBarParam = -1;
		lastStepGateButtons.fill(-1);
		suppressStepGateButtonApply = false;
		lastClockSource = -1;
		lastClockDivision = -1;
		lastExtClockRes = -1;
	}

	void onReset() override {
		std::lock_guard<std::recursive_mutex> lock(dataMutex);
		for (auto& p : patterns)
			p = TrackerPattern();
		patternAdvanceOffset = 0;
		resetRuntimeState();
		heldLengthSteps = computeEffectiveLength();
	}

		void clearSelectedStep() {
		std::lock_guard<std::recursive_mutex> lock(dataMutex);
		int track = clamp((int)std::round(params[EDIT_TRACK_PARAM].getValue()) - 1, 0, 3);
		int step = clamp((int)std::round(params[EDIT_STEP_PARAM].getValue()) - 1, 0, 63);
		currentPattern().tracks[track].steps[step] = TrackerStep();
		lastEditTrack = -1; // force reload
		lastEditPattern = -1;
	}

	void copySelectedStep() {
		std::lock_guard<std::recursive_mutex> lock(dataMutex);
		int track = clamp((int)std::round(params[EDIT_TRACK_PARAM].getValue()) - 1, 0, 3);
		int step = clamp((int)std::round(params[EDIT_STEP_PARAM].getValue()) - 1, 0, 63);
		clipboardStep() = currentPattern().tracks[track].steps[step];
		clipboardHasStep() = true;
	}

	void pasteSelectedStep() {
		std::lock_guard<std::recursive_mutex> lock(dataMutex);
		if (!clipboardHasStep()) return;
		int track = clamp((int)std::round(params[EDIT_TRACK_PARAM].getValue()) - 1, 0, 3);
		int step = clamp((int)std::round(params[EDIT_STEP_PARAM].getValue()) - 1, 0, 63);
		currentPattern().tracks[track].steps[step] = clipboardStep();
		lastEditTrack = -1;
		lastEditPattern = -1;
	}

	void clearSelectedTrack() {
		std::lock_guard<std::recursive_mutex> lock(dataMutex);
		int track = clamp((int)std::round(params[EDIT_TRACK_PARAM].getValue()) - 1, 0, 3);
		currentPattern().tracks[track] = TrackerTrack();
		lastEditTrack = -1;
		lastEditPattern = -1;
	}

	void clearCurrentPattern() {
		std::lock_guard<std::recursive_mutex> lock(dataMutex);
		int len = clamp(currentPattern().length, 1, 64);
		currentPattern() = TrackerPattern();
		currentPattern().length = len;
		lastEditTrack = -1;
		lastEditPattern = -1;
		lastPatternIndexForLength = -1;
	}

	void copyCurrentPattern() {
		std::lock_guard<std::recursive_mutex> lock(dataMutex);
		clipboardPattern() = currentPattern();
		clipboardHasPattern() = true;
	}

	void pasteCurrentPattern() {
		std::lock_guard<std::recursive_mutex> lock(dataMutex);
		if (!clipboardHasPattern())
			return;
		int len = clamp((int)std::round(params[LENGTH_PARAM].getValue()), 1, 64);
		currentPattern() = clipboardPattern();
		currentPattern().length = len; // keep current length setting
		lastEditTrack = -1;
		lastEditPattern = -1;
		lastPatternIndexForLength = -1;
	}

	void copySelectedTrack() {
		std::lock_guard<std::recursive_mutex> lock(dataMutex);
		int track = clamp((int)std::round(params[EDIT_TRACK_PARAM].getValue()) - 1, 0, 3);
		clipboardTrack() = currentPattern().tracks[track];
		clipboardHasTrack() = true;
	}

	void pasteSelectedTrack() {
		std::lock_guard<std::recursive_mutex> lock(dataMutex);
		if (!clipboardHasTrack())
			return;
		int track = clamp((int)std::round(params[EDIT_TRACK_PARAM].getValue()) - 1, 0, 3);
		currentPattern().tracks[track] = clipboardTrack();
		lastEditTrack = -1;
		lastEditPattern = -1;
	}

	void randomizeSelectedTrack() {
		std::lock_guard<std::recursive_mutex> lock(dataMutex);
		int track = clamp((int)std::round(params[EDIT_TRACK_PARAM].getValue()) - 1, 0, 3);
		int len = clamp(currentPattern().length, 1, 64);
		for (int i = 0; i < len; i++) {
			auto& s = currentPattern().tracks[track].steps[i];
			s.gate = random::uniform() < 0.35f;
			s.note = clamp((int)std::round(36.f + random::uniform() * 36.f), 0, 127);
			s.velocity = clamp((int)std::round(60.f + random::uniform() * 67.f), 1, 127);
			s.probability = 100;
		}
		lastEditTrack = -1;
		lastEditPattern = -1;
	}

	void randomizeCurrentPattern() {
		std::lock_guard<std::recursive_mutex> lock(dataMutex);
		int len = clamp(currentPattern().length, 1, 64);
		for (int t = 0; t < 4; t++) {
			for (int i = 0; i < len; i++) {
				auto& s = currentPattern().tracks[t].steps[i];
				s.gate = random::uniform() < 0.25f;
				s.note = clamp((int)std::round(36.f + random::uniform() * 36.f), 0, 127);
				s.velocity = clamp((int)std::round(60.f + random::uniform() * 67.f), 1, 127);
				s.probability = 100;
			}
		}
		lastEditTrack = -1;
		lastEditPattern = -1;
	}

	void applyFixedVelocityToSelectedTrack() {
		std::lock_guard<std::recursive_mutex> lock(dataMutex);
		int track = clamp((int)std::round(params[EDIT_TRACK_PARAM].getValue()) - 1, 0, 3);
		for (int i = 0; i < 64; i++) {
			currentPattern().tracks[track].steps[i].velocity = 127;
		}
		lastEditTrack = -1;
		lastEditPattern = -1;
	}

	void postScaleSelectedTrack() {
		std::lock_guard<std::recursive_mutex> lock(dataMutex);
		int track = clamp((int)std::round(params[EDIT_TRACK_PARAM].getValue()) - 1, 0, 3);
		int scale = clamp((int)std::round(params[SCALE_PARAM].getValue()), 0, 8);
		int root = clamp((int)std::round(params[ROOT_PARAM].getValue()), 0, 11);
		for (int i = 0; i < 64; i++) {
			auto& s = currentPattern().tracks[track].steps[i];
			s.note = quantizeNoteToScale(s.note, scale, root);
		}
		lastEditTrack = -1;
		lastEditPattern = -1;
	}

	void copySelectedBar() {
		std::lock_guard<std::recursive_mutex> lock(dataMutex);
		int track = clamp((int)std::round(params[EDIT_TRACK_PARAM].getValue()) - 1, 0, 3);
		int step = clamp((int)std::round(params[EDIT_STEP_PARAM].getValue()) - 1, 0, 63);
		int barStart = (step / 16) * 16;
		for (int i = 0; i < 16; i++) {
			clipboardBar()[i] = currentPattern().tracks[track].steps[barStart + i];
		}
		clipboardHasBar() = true;
	}

	void cutSelectedBar() {
		copySelectedBar();
		std::lock_guard<std::recursive_mutex> lock(dataMutex);
		int track = clamp((int)std::round(params[EDIT_TRACK_PARAM].getValue()) - 1, 0, 3);
		int step = clamp((int)std::round(params[EDIT_STEP_PARAM].getValue()) - 1, 0, 63);
		int barStart = (step / 16) * 16;
		for (int i = 0; i < 16; i++) {
			currentPattern().tracks[track].steps[barStart + i] = TrackerStep();
		}
		lastEditTrack = -1;
		lastEditPattern = -1;
	}

	void clearSelectedBar() {
		std::lock_guard<std::recursive_mutex> lock(dataMutex);
		int track = clamp((int)std::round(params[EDIT_TRACK_PARAM].getValue()) - 1, 0, 3);
		int step = clamp((int)std::round(params[EDIT_STEP_PARAM].getValue()) - 1, 0, 63);
		int barStart = (step / 16) * 16;
		for (int i = 0; i < 16; i++) {
			currentPattern().tracks[track].steps[barStart + i] = TrackerStep();
		}
		lastEditTrack = -1;
		lastEditPattern = -1;
	}

	void pasteSelectedBar() {
		std::lock_guard<std::recursive_mutex> lock(dataMutex);
		if (!clipboardHasBar()) return;
		int track = clamp((int)std::round(params[EDIT_TRACK_PARAM].getValue()) - 1, 0, 3);
		int step = clamp((int)std::round(params[EDIT_STEP_PARAM].getValue()) - 1, 0, 63);
		int barStart = (step / 16) * 16;
		for (int i = 0; i < 16; i++) {
			currentPattern().tracks[track].steps[barStart + i] = clipboardBar()[i];
		}
		lastEditTrack = -1;
		lastEditPattern = -1;
	}

	void copySelectedBarAllTracks() {
		std::lock_guard<std::recursive_mutex> lock(dataMutex);
		int step = clamp((int)std::round(params[EDIT_STEP_PARAM].getValue()) - 1, 0, 63);
		int barStart = (step / 16) * 16;
		for (int t = 0; t < 4; t++) {
			for (int i = 0; i < 16; i++) {
				clipboardAllTracksBar()[t][i] = currentPattern().tracks[t].steps[barStart + i];
			}
		}
		clipboardHasAllTracksBar() = true;
	}

	void pasteSelectedBarAllTracks() {
		std::lock_guard<std::recursive_mutex> lock(dataMutex);
		if (!clipboardHasAllTracksBar()) return;
		int step = clamp((int)std::round(params[EDIT_STEP_PARAM].getValue()) - 1, 0, 63);
		int barStart = (step / 16) * 16;
		for (int t = 0; t < 4; t++) {
			for (int i = 0; i < 16; i++) {
				currentPattern().tracks[t].steps[barStart + i] = clipboardAllTracksBar()[t][i];
			}
		}
		lastEditTrack = -1;
		lastEditPattern = -1;
	}

	void fillBarWithRoll() {
		std::lock_guard<std::recursive_mutex> lock(dataMutex);
		int track = clamp((int)std::round(params[EDIT_TRACK_PARAM].getValue()) - 1, 0, 3);
		int step = clamp((int)std::round(params[EDIT_STEP_PARAM].getValue()) - 1, 0, 63);
		int barStart = (step / 16) * 16;
		for (int i = 0; i < 16; i++) {
			auto& s = currentPattern().tracks[track].steps[barStart + i];
			s.gate = true;
			s.ratchet = (i % 4 == 3) ? 4 : 2;
			s.velocity = (i % 4 == 0) ? 120 : 90;
			s.probability = 100;
			s.accent = (i % 4 == 0);
		}
		lastEditTrack = -1;
		lastEditPattern = -1;
	}

	static bool isGhostNote(const TrackerStep& s) {
		return s.gate && !s.accent && s.velocity <= 55 && s.probability <= 60 && s.ratchet <= 1;
	}

	void addGhostNotesToBar() {
		std::lock_guard<std::recursive_mutex> lock(dataMutex);
		int track = clamp((int)std::round(params[EDIT_TRACK_PARAM].getValue()) - 1, 0, 3);
		int step = clamp((int)std::round(params[EDIT_STEP_PARAM].getValue()) - 1, 0, 63);
		int barStart = (step / 16) * 16;
		for (int i = 0; i < 16; i++) {
			auto& s = currentPattern().tracks[track].steps[barStart + i];
			if (!s.gate && (i % 2 == 1)) {
				s.gate = true;
				s.velocity = 45;
				s.probability = 45;
				s.ratchet = 1;
				s.accent = false;
			}
		}
		lastEditTrack = -1;
		lastEditPattern = -1;
	}

	void clearGhostNotesFromSelectedStep() {
		std::lock_guard<std::recursive_mutex> lock(dataMutex);
		int track = clamp((int)std::round(params[EDIT_TRACK_PARAM].getValue()) - 1, 0, 3);
		int step = clamp((int)std::round(params[EDIT_STEP_PARAM].getValue()) - 1, 0, 63);
		auto& s = currentPattern().tracks[track].steps[step];
		if (isGhostNote(s)) {
			s = TrackerStep();
			lastEditTrack = -1;
			lastEditPattern = -1;
		}
	}

	void clearGhostNotesFromSelectedBar() {
		std::lock_guard<std::recursive_mutex> lock(dataMutex);
		int track = clamp((int)std::round(params[EDIT_TRACK_PARAM].getValue()) - 1, 0, 3);
		int step = clamp((int)std::round(params[EDIT_STEP_PARAM].getValue()) - 1, 0, 63);
		int barStart = (step / 16) * 16;
		for (int i = 0; i < 16; i++) {
			auto& s = currentPattern().tracks[track].steps[barStart + i];
			if (isGhostNote(s)) {
				s = TrackerStep();
			}
		}
		lastEditTrack = -1;
		lastEditPattern = -1;
	}

	static std::vector<bool> euclidean(int steps, int hits, int rotation) {
		std::vector<bool> out(steps, false);
		if (steps <= 0) return out;
		hits = clamp(hits, 0, steps);
		rotation = ((rotation % steps) + steps) % steps;
		int bucket = 0;
		for (int i = 0; i < steps; i++) {
			bucket += hits;
			if (bucket >= steps) {
				bucket -= steps;
				int idx = (i + rotation) % steps;
				out[idx] = true;
			}
		}
		return out;
	}

	void euclideanFillBar(int hits = 4, int rotation = 0) {
		std::lock_guard<std::recursive_mutex> lock(dataMutex);
		int track = clamp((int)std::round(params[EDIT_TRACK_PARAM].getValue()) - 1, 0, 3);
		int step = clamp((int)std::round(params[EDIT_STEP_PARAM].getValue()) - 1, 0, 63);
		int barStart = (step / 16) * 16;
		auto pat = euclidean(16, hits, rotation);
		for (int i = 0; i < 16; i++) {
			auto& s = currentPattern().tracks[track].steps[barStart + i];
			s.gate = pat[i];
			if (s.gate) {
				s.velocity = (i % 4 == 0) ? 110 : 90;
				s.probability = 100;
			}
		}
		lastEditTrack = -1;
		lastEditPattern = -1;
	}

	void euclideanMelodicFillBar(int hits = 4, int rotation = 0) {
		std::lock_guard<std::recursive_mutex> lock(dataMutex);
		int track = clamp((int)std::round(params[EDIT_TRACK_PARAM].getValue()) - 1, 0, 3);
		int step = clamp((int)std::round(params[EDIT_STEP_PARAM].getValue()) - 1, 0, 63);
		int barStart = (step / 16) * 16;
		int scale = clamp((int)std::round(params[SCALE_PARAM].getValue()), 0, 8);
		int root = clamp((int)std::round(params[ROOT_PARAM].getValue()), 0, 11);
		auto pat = euclidean(16, hits, rotation);
		std::vector<int> degrees = {0, 2, 4, 7, 9, 7, 4, 2, 5, 3, 7, 10};
		int hitIndex = 0;
		for (int i = 0; i < 16; i++) {
			auto& s = currentPattern().tracks[track].steps[barStart + i];
			s.gate = pat[i];
			if (s.gate) {
				int d = degrees[hitIndex % (int)degrees.size()];
				int note = 60 + d + ((hitIndex % 3 == 0) ? 0 : (hitIndex % 3 == 1 ? 12 : -12));
				s.note = quantizeNoteToScale(clamp(note, 0, 127), scale, root);
				s.velocity = (i % 4 == 0) ? 115 : 90;
				s.probability = 100;
				s.ratchet = 1;
				hitIndex++;
			}
		}
		lastEditTrack = -1;
		lastEditPattern = -1;
	}

	void generateJunglePattern() {
		std::lock_guard<std::recursive_mutex> lock(dataMutex);
		int track = clamp((int)std::round(params[EDIT_TRACK_PARAM].getValue()) - 1, 0, 3);
		int step = clamp((int)std::round(params[EDIT_STEP_PARAM].getValue()) - 1, 0, 63);
		int barStart = (step / 16) * 16;
		for (int i = 0; i < 16; i++) {
			auto& s = currentPattern().tracks[track].steps[barStart + i];
			s = TrackerStep();
			bool kick = (i == 0 || i == 10);
			bool snare = (i == 4 || i == 12);
			bool ghost = (i == 7 || i == 9 || i == 15);
			bool hat = (i % 2 == 0);
			if (kick) { s.gate = true; s.velocity = 120; s.note = 36; s.accent = true; }
			else if (snare) { s.gate = true; s.velocity = 115; s.note = 38; s.ratchet = (i == 12) ? 2 : 1; s.accent = true; }
			else if (ghost) { s.gate = true; s.velocity = 55; s.note = 40; s.probability = 60; }
			else if (hat) { s.gate = true; s.velocity = 75; s.note = 42; s.probability = 85; }
		}
		lastEditTrack = -1;
		lastEditPattern = -1;
	}

	void mutateBar() {
		std::lock_guard<std::recursive_mutex> lock(dataMutex);
		int track = clamp((int)std::round(params[EDIT_TRACK_PARAM].getValue()) - 1, 0, 3);
		int step = clamp((int)std::round(params[EDIT_STEP_PARAM].getValue()) - 1, 0, 63);
		int barStart = (step / 16) * 16;
		for (int i = 0; i < 16; i++) {
			auto& s = currentPattern().tracks[track].steps[barStart + i];
			if (random::uniform() < 0.15f) s.gate = !s.gate;
			if (random::uniform() < 0.2f) s.velocity = clamp(s.velocity + (int)std::round((random::uniform() - 0.5f) * 40.f), 1, 127);
			if (random::uniform() < 0.2f) s.probability = clamp(s.probability + (int)std::round((random::uniform() - 0.5f) * 50.f), 0, 100);
			if (random::uniform() < 0.15f) s.ratchet = clamp(1 + (int)std::floor(random::uniform() * 4.f), 1, 8);
			if (random::uniform() < 0.1f) s.note = clamp(s.note + (int)std::round((random::uniform() - 0.5f) * 6.f), 0, 127);
		}
		lastEditTrack = -1;
		lastEditPattern = -1;
	}

	void humanizeBar() {
		std::lock_guard<std::recursive_mutex> lock(dataMutex);
		int track = clamp((int)std::round(params[EDIT_TRACK_PARAM].getValue()) - 1, 0, 3);
		int step = clamp((int)std::round(params[EDIT_STEP_PARAM].getValue()) - 1, 0, 63);
		int barStart = (step / 16) * 16;
		for (int i = 0; i < 16; i++) {
			auto& s = currentPattern().tracks[track].steps[barStart + i];
			if (s.gate) {
				s.velocity = clamp(s.velocity + (int)std::round((random::uniform() - 0.5f) * 30.f), 1, 127);
				s.nudge = clamp(s.nudge + (int)std::round((random::uniform() - 0.5f) * 6.f), -12, 12);
			}
		}
		lastEditTrack = -1;
		lastEditPattern = -1;
	}

	void randomizeProbabilitiesBar() {
		std::lock_guard<std::recursive_mutex> lock(dataMutex);
		int track = clamp((int)std::round(params[EDIT_TRACK_PARAM].getValue()) - 1, 0, 3);
		int step = clamp((int)std::round(params[EDIT_STEP_PARAM].getValue()) - 1, 0, 63);
		int barStart = (step / 16) * 16;
		for (int i = 0; i < 16; i++) {
			auto& s = currentPattern().tracks[track].steps[barStart + i];
			if (s.gate) s.probability = clamp((int)std::round(30.f + random::uniform() * 70.f), 0, 100);
		}
		lastEditTrack = -1;
		lastEditPattern = -1;
	}

	void randomizeRatchetsBar() {
		std::lock_guard<std::recursive_mutex> lock(dataMutex);
		int track = clamp((int)std::round(params[EDIT_TRACK_PARAM].getValue()) - 1, 0, 3);
		int step = clamp((int)std::round(params[EDIT_STEP_PARAM].getValue()) - 1, 0, 63);
		int barStart = (step / 16) * 16;
		for (int i = 0; i < 16; i++) {
			auto& s = currentPattern().tracks[track].steps[barStart + i];
			if (s.gate) {
				float r = random::uniform();
				s.ratchet = (r < 0.6f) ? 1 : (r < 0.8f ? 2 : (r < 0.9f ? 3 : 4));
			}
		}
		lastEditTrack = -1;
		lastEditPattern = -1;
	}

	void clearAccentsBar() {
		std::lock_guard<std::recursive_mutex> lock(dataMutex);
		int track = clamp((int)std::round(params[EDIT_TRACK_PARAM].getValue()) - 1, 0, 3);
		int step = clamp((int)std::round(params[EDIT_STEP_PARAM].getValue()) - 1, 0, 63);
		int barStart = (step / 16) * 16;
		for (int i = 0; i < 16; i++) currentPattern().tracks[track].steps[barStart + i].accent = false;
		lastEditTrack = -1; lastEditPattern = -1;
	}

	void clearNudgesBar() {
		std::lock_guard<std::recursive_mutex> lock(dataMutex);
		int track = clamp((int)std::round(params[EDIT_TRACK_PARAM].getValue()) - 1, 0, 3);
		int step = clamp((int)std::round(params[EDIT_STEP_PARAM].getValue()) - 1, 0, 63);
		int barStart = (step / 16) * 16;
		for (int i = 0; i < 16; i++) currentPattern().tracks[track].steps[barStart + i].nudge = 0;
		lastEditTrack = -1; lastEditPattern = -1;
	}

	void clearRatchetsBar() {
		std::lock_guard<std::recursive_mutex> lock(dataMutex);
		int track = clamp((int)std::round(params[EDIT_TRACK_PARAM].getValue()) - 1, 0, 3);
		int step = clamp((int)std::round(params[EDIT_STEP_PARAM].getValue()) - 1, 0, 63);
		int barStart = (step / 16) * 16;
		for (int i = 0; i < 16; i++) currentPattern().tracks[track].steps[barStart + i].ratchet = 1;
		lastEditTrack = -1; lastEditPattern = -1;
	}

	void fillEveryNSteps(int n = 4) {
		std::lock_guard<std::recursive_mutex> lock(dataMutex);
		int track = clamp((int)std::round(params[EDIT_TRACK_PARAM].getValue()) - 1, 0, 3);
		int step = clamp((int)std::round(params[EDIT_STEP_PARAM].getValue()) - 1, 0, 63);
		int barStart = (step / 16) * 16;
		for (int i = 0; i < 16; i++) {
			auto& s = currentPattern().tracks[track].steps[barStart + i];
			if (i % n == 0) {
				s.gate = true;
				s.velocity = 100;
				s.probability = 100;
				s.ratchet = 1;
			}
		}
		lastEditTrack = -1; lastEditPattern = -1;
	}

	void generateMelodyInScale() {
		std::lock_guard<std::recursive_mutex> lock(dataMutex);
		int track = clamp((int)std::round(params[EDIT_TRACK_PARAM].getValue()) - 1, 0, 3);
		int step = clamp((int)std::round(params[EDIT_STEP_PARAM].getValue()) - 1, 0, 63);
		int barStart = (step / 16) * 16;
		int scale = clamp((int)std::round(params[SCALE_PARAM].getValue()), 0, 8);
		int root = clamp((int)std::round(params[ROOT_PARAM].getValue()), 0, 11);
		int base = 60;
		for (int i = 0; i < 16; i++) {
			auto& s = currentPattern().tracks[track].steps[barStart + i];
			s.gate = (random::uniform() < 0.7f);
			int degree = (int)std::floor(random::uniform() * 8.f) - 2; // around scale
			int candidate = base + degree * 2;
			s.note = quantizeNoteToScale(clamp(candidate, 36, 84), scale, root);
			s.velocity = clamp((int)std::round(70.f + random::uniform() * 50.f), 1, 127);
			s.probability = (random::uniform() < 0.2f) ? 60 : 100;
			s.ratchet = 1;
			s.accent = (i % 4 == 0);
		}
		lastEditTrack = -1; lastEditPattern = -1;
	}

	void generateArpMelody() {
		std::lock_guard<std::recursive_mutex> lock(dataMutex);
		int track = clamp((int)std::round(params[EDIT_TRACK_PARAM].getValue()) - 1, 0, 3);
		int step = clamp((int)std::round(params[EDIT_STEP_PARAM].getValue()) - 1, 0, 63);
		int barStart = (step / 16) * 16;
		int scale = clamp((int)std::round(params[SCALE_PARAM].getValue()), 0, 8);
		int root = clamp((int)std::round(params[ROOT_PARAM].getValue()), 0, 11);
		std::vector<int> degrees = {0,2,4,7,4,2,7,4};
		for (int i = 0; i < 16; i++) {
			auto& s = currentPattern().tracks[track].steps[barStart + i];
			s.gate = true;
			int d = degrees[i % (int)degrees.size()];
			int note = 60 + d;
			if (i >= 8) note += 12;
			s.note = quantizeNoteToScale(clamp(note, 0, 127), scale, root);
			s.velocity = (i % 4 == 0) ? 115 : 85;
			s.probability = 100;
			s.ratchet = 1;
			s.accent = (i % 4 == 0);
		}
		lastEditTrack = -1; lastEditPattern = -1;
	}

	int transposeSemitonesFromParams() {
		int amount = (int)std::round(params[TRANSPOSE_PARAM].getValue());
		int unit = (int)std::round(params[TRANSPOSE_UNIT_PARAM].getValue());
		return (unit == 1) ? amount * 12 : amount;
	}

	void transposeStep(int semitones) {
		std::lock_guard<std::recursive_mutex> lock(dataMutex);
		int track = clamp((int)std::round(params[EDIT_TRACK_PARAM].getValue()) - 1, 0, 3);
		int step = clamp((int)std::round(params[EDIT_STEP_PARAM].getValue()) - 1, 0, 63);
		auto& s = currentPattern().tracks[track].steps[step];
		s.note = clamp(s.note + semitones, 0, 127);
		lastEditTrack = -1; lastEditPattern = -1;
	}

	void transposeBar(int semitones) {
		std::lock_guard<std::recursive_mutex> lock(dataMutex);
		int track = clamp((int)std::round(params[EDIT_TRACK_PARAM].getValue()) - 1, 0, 3);
		int step = clamp((int)std::round(params[EDIT_STEP_PARAM].getValue()) - 1, 0, 63);
		int barStart = (step / 16) * 16;
		for (int i = 0; i < 16; i++) {
			auto& s = currentPattern().tracks[track].steps[barStart + i];
			s.note = clamp(s.note + semitones, 0, 127);
		}
		lastEditTrack = -1; lastEditPattern = -1;
	}

	void transposeTrack(int semitones) {
		std::lock_guard<std::recursive_mutex> lock(dataMutex);
		int track = clamp((int)std::round(params[EDIT_TRACK_PARAM].getValue()) - 1, 0, 3);
		for (int i = 0; i < 64; i++) {
			auto& s = currentPattern().tracks[track].steps[i];
			s.note = clamp(s.note + semitones, 0, 127);
		}
		lastEditTrack = -1; lastEditPattern = -1;
	}

	void transposePattern(int semitones) {
		std::lock_guard<std::recursive_mutex> lock(dataMutex);
		for (int t = 0; t < 4; t++) {
			for (int i = 0; i < 64; i++) {
				auto& s = currentPattern().tracks[t].steps[i];
				s.note = clamp(s.note + semitones, 0, 127);
			}
		}
		lastEditTrack = -1; lastEditPattern = -1;
	}

	void advanceStep() {
		int len = clamp(heldLengthSteps, 1, 64);
		playStep++;
		if (playStep >= len) {
			playStep = 0;
			loopCount++;
			eopPulse.trigger(0.001f);
		}
	}

	void triggerStepGates() {
		const TrackerPattern& p = currentPattern();
		int len = std::max(1, p.length);
		int step = clamp(playStep, 0, len - 1);
		static int gateLogCount = 0;
		if (gateLogCount < 200) {
			int gatesOn = 0;
			for (int t = 0; t < 4; t++) if (p.tracks[t].steps[step].gate) gatesOn++;
			trackerSeqLog("triggerStepGates step=" + std::to_string(step+1) + " gatesOn=" + std::to_string(gatesOn));
			gateLogCount++;
		}
		float gateLenPct = clamp(params[GATE_LENGTH_PARAM].getValue(), 1.f, 100.f);
		if (inputs[GATE_LENGTH_CV_INPUT].isConnected()) {
			gateLenPct = clamp(gateLenPct + inputs[GATE_LENGTH_CV_INPUT].getVoltage() * 10.f, 1.f, 100.f);
		}
		int divIndex = clamp((int)std::round(params[CLOCK_DIVISION_PARAM].getValue()), 0, 3);
		float bpm = clamp(params[BPM_PARAM].getValue(), 20.f, 300.f);
		float fallbackStepSeconds = (60.f / bpm) * divisionBeats(divIndex);
		float stepSeconds = lastStepSeconds;
		if (stepSeconds < 0.001f || stepSeconds > 10.f)
			stepSeconds = fallbackStepSeconds;
		int totalSamples = std::max(1, (int)std::round(stepSeconds * APP->engine->getSampleRate()));

		heldLengthSteps = computeEffectiveLength();

		float randomness = clamp(sanitizeTracker(params[RANDOMNESS_PARAM].getValue()), 0.f, 100.f);
		if (inputs[RANDOMNESS_CV_INPUT].isConnected())
			randomness = clamp(randomness + sanitizeTracker(inputs[RANDOMNESS_CV_INPUT].getVoltage()) * 10.f, 0.f, 100.f);
		bool gateCvConnected = inputs[GATE_CV_INPUT].isConnected();
		bool gateCvHigh = (!gateCvConnected) || (inputs[GATE_CV_INPUT].getVoltage() >= 1.f);
		bool probCvConnected = inputs[PROBABILITY_CV_INPUT].isConnected();
		float probCv = probCvConnected ? clamp(inputs[PROBABILITY_CV_INPUT].getVoltage() / 10.f, 0.f, 1.f) : 1.f;
		bool ratchetCvConnected = inputs[RATCHET_CV_INPUT].isConnected();
		float ratchetCv = ratchetCvConnected ? inputs[RATCHET_CV_INPUT].getVoltage() : 0.f;
		bool velocityCvConnected = inputs[VELOCITY_CV_INPUT].isConnected();
		float velocityCv = velocityCvConnected ? inputs[VELOCITY_CV_INPUT].getVoltage() : 0.f;
		bool nudgeCvConnected = inputs[NUDGE_CV_INPUT].isConnected();
		float nudgeCv = nudgeCvConnected ? inputs[NUDGE_CV_INPUT].getVoltage() : 0.f;

		bool anySolo = false;
		for (int st = 0; st < 4; st++) {
			if (params[TRACK1_SOLO_PARAM + st].getValue() > 0.5f) { anySolo = true; break; }
		}
		bool fillActive = inputs[FILL_CV_INPUT].isConnected() && inputs[FILL_CV_INPUT].getVoltage() >= 1.f;
		bool condCvConnected = inputs[CONDITION_CV_INPUT].isConnected();
		int condCvValue = COND_ALWAYS;
		if (condCvConnected) {
			float cv = clamp(inputs[CONDITION_CV_INPUT].getVoltage(), 0.f, 10.f);
			condCvValue = clamp((int)std::round((cv / 10.f) * (float)(COND_COUNT - 1)), 0, COND_COUNT - 1);
		}
		bool prevTrackPlayedThisStep = false;
		for (int t = 0; t < 4; t++) {
			bool trackMuted = params[TRACK1_MUTE_PARAM + t].getValue() > 0.5f;
			bool trackSolo = params[TRACK1_SOLO_PARAM + t].getValue() > 0.5f;
			bool trackRun = anySolo ? trackSolo : !trackMuted;
			const TrackerStep& s = p.tracks[t].steps[step];
			bool baseGate = s.gate;
			float prob = clamp((float)s.probability, 0.f, 100.f) / 100.f;
			prob *= probCv;

			int cond = condCvConnected ? condCvValue : clamp(s.condition, 0, COND_COUNT - 1);
			bool condPass = true;
			bool prevPlayed = lastStepPlayed[t][step];
			switch (cond) {
				case COND_ALWAYS: condPass = true; break;
				case COND_1_2: condPass = (loopCount % 2) == 0; break;
				case COND_2_2: condPass = (loopCount % 2) == 1; break;
				case COND_1_4: condPass = (loopCount % 4) == 0; break;
				case COND_2_4: condPass = (loopCount % 4) == 1; break;
				case COND_3_4: condPass = (loopCount % 4) == 2; break;
				case COND_4_4: condPass = (loopCount % 4) == 3; break;
				case COND_FILL: condPass = fillActive; break;
				case COND_NOT_FILL: condPass = !fillActive; break;
				case COND_PRE: condPass = prevPlayed; break;
				case COND_NOT_PRE: condPass = !prevPlayed; break;
				case COND_1ST: condPass = (loopCount == 0); break;
				case COND_NOT_1ST: condPass = (loopCount != 0); break;
				case COND_NEI: condPass = prevTrackPlayedThisStep; break;
				case COND_NOT_NEI: condPass = !prevTrackPlayedThisStep; break;
				default: condPass = true; break;
			}

			bool shouldPlay = false;
			if (randomness <= 0.01f) {
				// No randomness: play exactly as programmed.
				shouldPlay = baseGate && condPass && (random::uniform() < prob);
			} else {
				float r = clamp(randomness, 0.f, 100.f) / 100.f;
				if (baseGate) {
					// Thin out some gated steps as randomness increases.
					float keepChance = prob * (1.f - (r * 0.75f));
					shouldPlay = condPass && (random::uniform() < keepChance);
				} else {
					// Add some ungated steps as randomness increases.
					float addChance = r * 0.35f;
					shouldPlay = condPass && (random::uniform() < addChance);
				}
			}
			bool actualPlay = trackRun && shouldPlay && gateCvHigh;
			// A multi-step note from an earlier step holds this track:
			// new triggers are suppressed until its length expires.
			bool longActiveBefore = longNoteSamplesRemaining[t] > 0;
			if (longActiveBefore)
				actualPlay = false;
			lastStepPlayed[t][step] = actualPlay;
			prevTrackPlayedThisStep = actualPlay;

			// Latch output velocity for this step (stored + accent +
			// Velocity CV), unless a long note is currently holding.
			if (!longActiveBefore) {
				int velBase = clamp(s.velocity, 0, 127);
				if (s.accent)
					velBase = clamp(velBase + 30, 0, 127);
				int velCandidate = velBase;
				if (velocityCvConnected)
					velCandidate = clamp(velBase + (int) std::round(sanitizeTracker(velocityCv) * 12.7f), 0, 127);
				latchedVelocity[t] = velCandidate;
			}

			int ratchet = clamp(s.ratchet + (ratchetCvConnected ? (int)std::round(ratchetCv) : 0), 1, 8);
			int interval = std::max(1, totalSamples / ratchet);
			float stepGatePct = (s.gateLength > 0) ? clamp((float)s.gateLength, 1.f, 100.f) : gateLenPct;
			int gateSamples = std::max(1, (int)std::round(interval * (stepGatePct / 100.f)));
			int nudgeBase = clamp(s.nudge + (nudgeCvConnected ? (int)std::round(nudgeCv * 1.2f) : 0), -12, 12);
			int nudgeSamples = (int)std::round((nudgeBase / 100.f) * totalSamples);
			nudgeSamples = std::max(0, nudgeSamples); // negative nudge ignored for now (can't pre-trigger)
			bool longNote = s.gateLength > 100;

			if (longActiveBefore) {
				// A multi-step note is holding this track. Preserve its
				// scheduler and held pitch/velocity untouched.
			} else if (actualPlay && longNote) {
				int totalDur = std::max(1, (int)std::round(totalSamples * ((float)s.gateLength / 100.f)));
				longNoteSamplesRemaining[t] = totalDur;
				// Latch the onset pitch (quantize + Note CV as heard now).
				{
					int onsetNote = s.note;
					bool quantizeOn = params[QUANTIZE_PARAM].getValue() > 0.5f;
					if (quantizeOn) {
						int scaleIdx = clamp((int)std::round(sanitizeTracker(params[SCALE_PARAM].getValue())), 0, 8);
						int rootIdx = clamp((int)std::round(sanitizeTracker(params[ROOT_PARAM].getValue())), 0, 11);
						onsetNote = quantizeNoteToScale(onsetNote, scaleIdx, rootIdx);
					}
					if (inputs[NOTE_CV_INPUT].isConnected())
						onsetNote = clamp((int)std::round((float)onsetNote + sanitizeTracker(inputs[NOTE_CV_INPUT].getVoltage()) * 12.f), 0, 127);
					heldPitchMidi[t] = onsetNote;
				}
				if (ratchet > 1) {
					// Spread repeats over the whole note duration; each
					// pulse duty uses the global Gate Length percentage.
					int intervalLong = std::max(1, totalDur / ratchet);
					ratchetIntervalSamples[t] = intervalLong;
					ratchetGateSamples[t] = std::max(1, (int)std::round(intervalLong * (gateLenPct / 100.f)));
					ratchetsLeft[t] = ratchet;
				}
				else {
					ratchetIntervalSamples[t] = totalDur;
					ratchetGateSamples[t] = totalDur;
					ratchetsLeft[t] = 1;
				}
				ratchetCountdown[t] = nudgeSamples;
				nudgeDelaySamples[t] = nudgeSamples;
				gateSamplesRemaining[t] = 0; // will be fired by scheduler
			} else if (actualPlay) {
				ratchetsLeft[t] = ratchet;
				ratchetIntervalSamples[t] = interval;
				ratchetGateSamples[t] = gateSamples;
				ratchetCountdown[t] = nudgeSamples;
				nudgeDelaySamples[t] = nudgeSamples;
				gateSamplesRemaining[t] = 0; // will be fired by scheduler
			} else {
				ratchetsLeft[t] = 0;
				ratchetIntervalSamples[t] = 0;
				ratchetGateSamples[t] = 0;
				ratchetCountdown[t] = 0;
				nudgeDelaySamples[t] = 0;
				gateSamplesRemaining[t] = 0;
			}
		}
	}

	void syncStepGateButtonsFromPattern() {
		int track = clamp((int)std::round(params[EDIT_TRACK_PARAM].getValue()) - 1, 0, 3);
		int bar = clamp((int)std::round(params[EDIT_BAR_PARAM].getValue()) - 1, 0, 3);
		int start = bar * 16;
		suppressStepGateButtonApply = true;
		for (int i = 0; i < 16; i++) {
			int step = start + i;
			int v = currentPattern().tracks[track].steps[step].gate ? 1 : 0;
			params[STEP_GATE_BUTTON_PARAM + i].setValue((float)v);
			lastStepGateButtons[i] = v;
			// Keep spoken names in the current track/bar context.
			if (paramQuantities[STEP_GATE_BUTTON_PARAM + i])
				paramQuantities[STEP_GATE_BUTTON_PARAM + i]->name = string::f("Track %d bar %d step %d gate", track + 1, bar + 1, i + 1);
		}
		suppressStepGateButtonApply = false;
	}

	void applyStepGateButtonsToPattern() {
		if (suppressStepGateButtonApply) return;
		int track = clamp((int)std::round(params[EDIT_TRACK_PARAM].getValue()) - 1, 0, 3);
		int bar = clamp((int)std::round(params[EDIT_BAR_PARAM].getValue()) - 1, 0, 3);
		int start = bar * 16;
		for (int i = 0; i < 16; i++) {
			int v = params[STEP_GATE_BUTTON_PARAM + i].getValue() > 0.5f ? 1 : 0;
			if (v == lastStepGateButtons[i]) continue;
			int step = start + i;
			currentPattern().tracks[track].steps[step].gate = (v != 0);
			lastStepGateButtons[i] = v;
			// Follow the edited step so detail controls point to it (no focus movement).
			params[EDIT_STEP_PARAM].setValue((float)(step + 1));
			params[EDIT_BAR_PARAM].setValue((float)(bar + 1));
			lastBarParam = bar;
			lastEditTrack = track;
			lastEditStep = step;
			lastEditPattern = currentPatternIndex();
			TrackerStep& cell = currentPattern().tracks[track].steps[step];
			params[NOTE_PARAM].setValue((float)cell.note);
			params[GATE_PARAM].setValue(cell.gate ? 1.f : 0.f);
			params[VELOCITY_PARAM].setValue((float)cell.velocity);
			params[PROBABILITY_PARAM].setValue((float)cell.probability);
			params[RATCHET_PARAM].setValue((float)cell.ratchet);
			params[NUDGE_PARAM].setValue((float)cell.nudge);
			params[ACCENT_PARAM].setValue(cell.accent ? 1.f : 0.f);
			params[STEP_GATE_LENGTH_PARAM].setValue((float)cell.gateLength);
			params[CONDITION_PARAM].setValue((float)cell.condition);
			lastNoteParam = cell.note;
			lastGateParam = cell.gate ? 1 : 0;
			lastVelocityParam = cell.velocity;
			lastProbabilityParam = cell.probability;
			lastRatchetParam = cell.ratchet;
			lastNudgeParam = cell.nudge;
			lastAccentParam = cell.accent ? 1 : 0;
			lastStepGateLengthParam = cell.gateLength;
			lastConditionParam = cell.condition;
			return;
		}
	}

	void syncFocusedCellParams() {
		int track = clamp((int)std::round(params[EDIT_TRACK_PARAM].getValue()) - 1, 0, 3);
		int step = clamp((int)std::round(params[EDIT_STEP_PARAM].getValue()) - 1, 0, 63);
		int bar = clamp((int)std::round(params[EDIT_BAR_PARAM].getValue()) - 1, 0, 3);
		int pattern = currentPatternIndex();

		// Bar/step sync
		if (bar != lastBarParam) {
			int newStep = clamp(bar * 16, 0, 63);
			params[EDIT_STEP_PARAM].setValue((float)(newStep + 1));
			step = newStep;
			lastBarParam = bar;
			lastEditStep = -1; // force reload
		} else {
			int stepBar = step / 16;
			if (stepBar != bar) {
				params[EDIT_BAR_PARAM].setValue((float)(stepBar + 1));
				bar = stepBar;
				lastBarParam = stepBar;
			}
		}

		applyStepGateButtonsToPattern();
		// Re-read in case a button changed selection.
		track = clamp((int)std::round(params[EDIT_TRACK_PARAM].getValue()) - 1, 0, 3);
		step = clamp((int)std::round(params[EDIT_STEP_PARAM].getValue()) - 1, 0, 63);
		bar = clamp((int)std::round(params[EDIT_BAR_PARAM].getValue()) - 1, 0, 3);
		pattern = currentPatternIndex();

		TrackerStep& cell = currentPattern().tracks[track].steps[step];

		int noteParam = clamp((int)std::round(params[NOTE_PARAM].getValue()), 0, 127);
		int gateParam = params[GATE_PARAM].getValue() > 0.5f ? 1 : 0;
		int velParam = clamp((int)std::round(params[VELOCITY_PARAM].getValue()), 0, 127);
		int probParam = clamp((int)std::round(params[PROBABILITY_PARAM].getValue()), 0, 100);
		int ratchetParam = clamp((int)std::round(params[RATCHET_PARAM].getValue()), 1, 8);
		int nudgeParam = clamp((int)std::round(params[NUDGE_PARAM].getValue()), -12, 12);
		int accentParam = params[ACCENT_PARAM].getValue() > 0.5f ? 1 : 0;
		int stepGateLenParam = clamp((int)std::round(sanitizeTracker(params[STEP_GATE_LENGTH_PARAM].getValue())), 0, 6400);
		int conditionParam = clamp((int)std::round(params[CONDITION_PARAM].getValue()), 0, COND_COUNT - 1);

		bool selectionChanged = (track != lastEditTrack) || (step != lastEditStep) || (pattern != lastEditPattern);
		if (selectionChanged) {
			// Load selected cell into params.
			params[NOTE_PARAM].setValue((float)cell.note);
			params[GATE_PARAM].setValue(cell.gate ? 1.f : 0.f);
			params[VELOCITY_PARAM].setValue((float)cell.velocity);
			params[PROBABILITY_PARAM].setValue((float)cell.probability);
			params[RATCHET_PARAM].setValue((float)cell.ratchet);
			params[NUDGE_PARAM].setValue((float)cell.nudge);
			params[ACCENT_PARAM].setValue(cell.accent ? 1.f : 0.f);
			params[STEP_GATE_LENGTH_PARAM].setValue((float)cell.gateLength);
			params[CONDITION_PARAM].setValue((float)cell.condition);
			lastEditTrack = track;
			lastEditStep = step;
			lastEditPattern = pattern;
			lastNoteParam = cell.note;
			lastGateParam = cell.gate ? 1 : 0;
			lastVelocityParam = cell.velocity;
			lastProbabilityParam = cell.probability;
			lastRatchetParam = cell.ratchet;
			lastNudgeParam = cell.nudge;
			lastAccentParam = cell.accent ? 1 : 0;
			lastStepGateLengthParam = cell.gateLength;
			lastConditionParam = cell.condition;
			syncStepGateButtonsFromPattern();
			return;
		}

		// Store param edits into selected cell.
		if (noteParam != lastNoteParam) {
			cell.note = noteParam;
			lastNoteParam = noteParam;
		}
		if (gateParam != lastGateParam) {
			cell.gate = (gateParam != 0);
			lastGateParam = gateParam;
			// Keep the 16-step bar gate view in sync when editing selected step details.
			int local = step - (bar * 16);
			if (local >= 0 && local < 16) {
				suppressStepGateButtonApply = true;
				params[STEP_GATE_BUTTON_PARAM + local].setValue(gateParam ? 1.f : 0.f);
				lastStepGateButtons[local] = gateParam;
				suppressStepGateButtonApply = false;
			}
		}
		if (velParam != lastVelocityParam) {
			cell.velocity = velParam;
			lastVelocityParam = velParam;
		}
		if (probParam != lastProbabilityParam) {
			cell.probability = probParam;
			lastProbabilityParam = probParam;
		}
		if (ratchetParam != lastRatchetParam) {
			cell.ratchet = ratchetParam;
			lastRatchetParam = ratchetParam;
		}
		if (nudgeParam != lastNudgeParam) {
			cell.nudge = nudgeParam;
			lastNudgeParam = nudgeParam;
		}
		if (accentParam != lastAccentParam) {
			cell.accent = accentParam != 0;
			lastAccentParam = accentParam;
		}
		if (stepGateLenParam != lastStepGateLengthParam) {
			cell.gateLength = stepGateLenParam;
			lastStepGateLengthParam = stepGateLenParam;
		}
		if (conditionParam != lastConditionParam) {
			cell.condition = conditionParam;
			lastConditionParam = conditionParam;
		}
	}

	void process(const ProcessArgs& args) override {
		std::unique_lock<std::recursive_mutex> lock(dataMutex, std::try_to_lock);
		if (!lock.owns_lock()) {
			return;
		}
		// Handle run/reset controls
		if (resetButtonTrigger.process(params[RESET_PARAM].getValue())) {
			trackerSeqLog("reset button");
			resetPlayhead();
		}
		if (resetInputTrigger.process(inputs[RESET_INPUT].getVoltage())) {
			trackerSeqLog("reset input");
			resetPlayhead();
		}
		if (mutateTrigger.process(sanitizeTracker(inputs[MUTATE_TRIGGER_INPUT].getVoltage()))) {
			mutateBar();
		}
		if (patternAdvanceTrigger.process(sanitizeTracker(inputs[PATTERN_ADVANCE_TRIGGER_INPUT].getVoltage()))) {
			patternAdvanceOffset++;
			if (patternAdvanceOffset > 1000000)
				patternAdvanceOffset = 0;
		}
		bool running = params[RUN_PARAM].getValue() > 0.5f;
		if (inputs[RUN_INPUT].isConnected()) {
			running = inputs[RUN_INPUT].getVoltage() >= 1.f;
		}
		if (!debugLoggedStart) {
			trackerSeqLog("process started. run=" + std::string(running ? "on" : "off") + " clockSource=" + std::to_string((int)std::round(params[CLOCK_SOURCE_PARAM].getValue())) + " bpm=" + std::to_string(params[BPM_PARAM].getValue()));
			debugLoggedStart = true;
		}
		if (running != lastRunningDebug) {
			trackerSeqLog("run changed: " + std::string(running ? "ON" : "OFF"));
			lastRunningDebug = running;
		}
		syncPatternLengthParam();
		int len = clamp(heldLengthSteps, 1, 64);
		if (playStep >= len)
			playStep = 0;
		syncFocusedCellParams();

		if (postScaleTrigger.process(params[POST_SCALE_PARAM].getValue())) {
			postScaleSelectedTrack();
		}
		if (fixedVelocityTrigger.process(params[FIXED_VELOCITY_PARAM].getValue())) {
			int mode = (int)std::round(params[FIXED_VELOCITY_MODE_PARAM].getValue());
			if (mode == 1) {
				applyFixedVelocityToSelectedTrack();
			}
		}
		if (applyTransposeTrigger.process(params[APPLY_TRANSPOSE_PARAM].getValue())) {
			int semi = transposeSemitonesFromParams();
			int target = (int)std::round(params[TRANSPOSE_TARGET_PARAM].getValue());
			switch (target) {
				case 0: transposeStep(semi); break;
				case 1: transposeBar(semi); break;
				case 2: transposeTrack(semi); break;
				default: transposePattern(semi); break;
			}
		}
		if (applyTransposePatternTrigger.process(params[APPLY_TRANSPOSE_PATTERN_PARAM].getValue())) {
			transposePattern(transposeSemitonesFromParams());
		}

		int clockSource = (int)std::round(params[CLOCK_SOURCE_PARAM].getValue());
		int divIndex = clamp((int)std::round(params[CLOCK_DIVISION_PARAM].getValue()), 0, 3);
		int extRes = clamp((int)std::round(params[EXT_CLOCK_RES_PARAM].getValue()), 0, 5);
		if (clockSource != lastClockSource || divIndex != lastClockDivision || extRes != lastExtClockRes) {
			phase = 0.0;
			extClockCount = 0;
			samplesSinceLastStep = 0.0;
			pendingStepTrigger = 0;
			lastClockSource = clockSource;
			lastClockDivision = divIndex;
			lastExtClockRes = extRes;
		}

		bool stepNow = false;
		if (running) {
			if (clockSource == 0) {
				// Internal clock
				float bpm = clamp(params[BPM_PARAM].getValue(), 20.f, 300.f);
				float stepSeconds = (60.f / bpm) * divisionBeats(divIndex);
				double freq = 1.0 / std::max(0.001f, stepSeconds);
				phase += freq * args.sampleTime;
				if (phase >= 1.0) {
					phase -= 1.0;
					stepNow = true;
				}
			} else {
				// External clock with resolution + division
				bool clockEdge = clockTrigger.process(inputs[CLOCK_INPUT].getVoltage());
				if (clockEdge) {
					extClockCount++;
					int pulsesPerStep = pulsesPerStepFromExternal(extRes, divIndex);
					if (extClockCount >= pulsesPerStep) {
						extClockCount = 0;
						stepNow = true;
					}
				}
			}
		} else {
			phase = 0.0;
			extClockCount = 0;
			pendingStepTrigger = 0;
			ratchetsLeft.fill(0);
			ratchetCountdown.fill(0);
			gateSamplesRemaining.fill(0);
			longNoteSamplesRemaining.fill(0);
		}

		samplesSinceLastStep += 1.0;
		if (stepNow) {
			float measured = (float)(samplesSinceLastStep / std::max(1.f, args.sampleRate));
			if (measured >= 0.001f && measured <= 10.f)
				lastStepSeconds = measured;
			samplesSinceLastStep = 0.0;
			advanceStep();
			stepPulse.trigger(0.001f);
			clockOutPulse.trigger(0.001f);
			if (debugStepLogCount < 200) {
				trackerSeqLog("stepNow playStep=" + std::to_string(playStep) + " len=" + std::to_string(len));
				debugStepLogCount++;
			}
			float swing = clamp(sanitizeTracker(params[SWING_PARAM].getValue()), 0.f, 100.f) / 100.f;
			if (inputs[SWING_CV_INPUT].isConnected())
				swing = clamp(swing + sanitizeTracker(inputs[SWING_CV_INPUT].getVoltage()) / 10.f, 0.f, 1.f);
			int delaySamples = 0;
			// Swing delays odd 16th-note steps (0-based step index odd)
			if ((playStep % 2) == 1 && swing > 0.f) {
				delaySamples = (int)std::round(lastStepSeconds * 0.33f * swing * args.sampleRate);
			}
			pendingStepTrigger = std::max(0, delaySamples);
			if (pendingStepTrigger == 0) {
				triggerStepGates();
			}
		}
		if (pendingStepTrigger > 0) {
			pendingStepTrigger--;
			if (pendingStepTrigger == 0 && running) {
				triggerStepGates();
			}
		}

		bool eop = eopPulse.process(args.sampleTime);
		outputs[EOP_OUTPUT].setVoltage(eop ? 10.f : 0.f);
		outputs[RUN_OUTPUT].setVoltage(running ? 10.f : 0.f);
		outputs[STEP_OUTPUT].setVoltage(stepPulse.process(args.sampleTime) ? 10.f : 0.f);
		outputs[CLOCK_OUT_OUTPUT].setVoltage(clockOutPulse.process(args.sampleTime) ? 10.f : 0.f);

		// Outputs
		const TrackerPattern& p = currentPattern();
		int outLen = std::max(1, clamp(p.length, 1, 64));
		int step = clamp(playStep, 0, outLen - 1);
		bool quantizeOn = params[QUANTIZE_PARAM].getValue() > 0.5f;
		int scale = clamp((int)std::round(params[SCALE_PARAM].getValue()), 0, 8);
		int root = clamp((int)std::round(params[ROOT_PARAM].getValue()), 0, 11);
		bool fixedVelOutput = (int)std::round(params[FIXED_VELOCITY_MODE_PARAM].getValue()) == 0; // Output only
		bool fixedVelPressed = params[FIXED_VELOCITY_PARAM].getValue() > 0.5f;
		bool noteCvConnected = inputs[NOTE_CV_INPUT].isConnected();
		float noteCv = noteCvConnected ? inputs[NOTE_CV_INPUT].getVoltage() : 0.f;

		bool anySoloOut = false;
		for (int st = 0; st < 4; st++) {
			if (params[TRACK1_SOLO_PARAM + st].getValue() > 0.5f) { anySoloOut = true; break; }
		}
		for (int t = 0; t < 4; t++) {
			const TrackerStep& s = p.tracks[t].steps[step];
			int note = s.note;
			if (longNoteSamplesRemaining[t] > 0) {
				note = heldPitchMidi[t];
			}
			else {
				if (quantizeOn)
					note = quantizeNoteToScale(note, scale, root);
				if (noteCvConnected)
					note = clamp((int)std::round((float)note + noteCv * 12.f), 0, 127);
			}
			float pitchV = (note - 60) / 12.f;
			outputs[TRACK1_PITCH_OUTPUT + t * 3].setVoltage(pitchV);

			bool trackMuted = params[TRACK1_MUTE_PARAM + t].getValue() > 0.5f;
			bool trackSolo = params[TRACK1_SOLO_PARAM + t].getValue() > 0.5f;
			bool trackRun = anySoloOut ? trackSolo : !trackMuted;
			if (running && trackRun && ratchetsLeft[t] > 0) {
				if (ratchetCountdown[t] <= 0) {
					gateSamplesRemaining[t] = ratchetGateSamples[t];
					ratchetsLeft[t]--;
					ratchetCountdown[t] = ratchetIntervalSamples[t];
				} else {
					ratchetCountdown[t]--;
				}
			}

			bool gateOn = running && trackRun && (gateSamplesRemaining[t] > 0);
			outputs[TRACK1_GATE_OUTPUT + t * 3].setVoltage(gateOn ? 10.f : 0.f);
			int vel = latchedVelocity[t];
			if (fixedVelOutput && fixedVelPressed)
				vel = 127;
			outputs[TRACK1_VEL_OUTPUT + t * 3].setVoltage((vel / 127.f) * 10.f);
			if (gateSamplesRemaining[t] > 0)
				gateSamplesRemaining[t]--;
			if (longNoteSamplesRemaining[t] > 0) {
				longNoteSamplesRemaining[t]--;
				if (longNoteSamplesRemaining[t] == 0) {
					ratchetsLeft[t] = 0;
					ratchetCountdown[t] = 0;
					gateSamplesRemaining[t] = 0;
				}
			}
		}

		lights[RUN_LIGHT].setBrightness(running ? 1.f : 0.f);

	}

	json_t* dataToJson() override {
		std::unique_lock<std::recursive_mutex> lock(dataMutex, std::try_to_lock);
		if (!lock.owns_lock()) {
			return json_object();
		}
		json_t* rootJ = json_object();
		json_object_set_new(rootJ, "version", json_integer(1));
		json_object_set_new(rootJ, "playStep", json_integer(playStep));
		json_object_set_new(rootJ, "patternAdvanceOffset", json_integer(patternAdvanceOffset));

		json_t* patternsJ = json_array();
		for (int pi = 0; pi < 16; pi++) {
			json_t* pJ = json_object();
			json_object_set_new(pJ, "length", json_integer(patterns[pi].length));
			json_t* tracksJ = json_array();
			for (int ti = 0; ti < 4; ti++) {
				json_t* tJ = json_object();
				json_t* stepsJ = json_array();
				for (int si = 0; si < 64; si++) {
					json_t* sJ = json_object();
					json_object_set_new(sJ, "note", json_integer(patterns[pi].tracks[ti].steps[si].note));
					json_object_set_new(sJ, "gate", json_boolean(patterns[pi].tracks[ti].steps[si].gate));
					json_object_set_new(sJ, "velocity", json_integer(patterns[pi].tracks[ti].steps[si].velocity));
					json_object_set_new(sJ, "probability", json_integer(patterns[pi].tracks[ti].steps[si].probability));
					json_object_set_new(sJ, "ratchet", json_integer(patterns[pi].tracks[ti].steps[si].ratchet));
					json_object_set_new(sJ, "nudge", json_integer(patterns[pi].tracks[ti].steps[si].nudge));
					json_object_set_new(sJ, "accent", json_boolean(patterns[pi].tracks[ti].steps[si].accent));
					json_object_set_new(sJ, "gateLength", json_integer(patterns[pi].tracks[ti].steps[si].gateLength));
					json_object_set_new(sJ, "condition", json_integer(patterns[pi].tracks[ti].steps[si].condition));
					json_array_append_new(stepsJ, sJ);
				}
				json_object_set_new(tJ, "steps", stepsJ);
				json_array_append_new(tracksJ, tJ);
			}
			json_object_set_new(pJ, "tracks", tracksJ);
			json_array_append_new(patternsJ, pJ);
		}
		json_object_set_new(rootJ, "patterns", patternsJ);
		return rootJ;
	}

	void dataFromJson(json_t* rootJ) override {
		std::lock_guard<std::recursive_mutex> lock(dataMutex);
		if (!rootJ)
			return;
		resetRuntimeState();
		json_t* playStepJ = json_object_get(rootJ, "playStep");
		if (playStepJ)
			playStep = clamp((int)json_integer_value(playStepJ), 0, 63);
		json_t* advanceOffsetJ = json_object_get(rootJ, "patternAdvanceOffset");
		if (advanceOffsetJ && json_is_integer(advanceOffsetJ))
			patternAdvanceOffset = clamp((int)json_integer_value(advanceOffsetJ), 0, 1000000);
		json_t* patternsJ = json_object_get(rootJ, "patterns");
		if (!patternsJ || !json_is_array(patternsJ))
			return;
		size_t pCount = std::min((size_t)16, json_array_size(patternsJ));
		for (size_t pi = 0; pi < pCount; pi++) {
			json_t* pJ = json_array_get(patternsJ, pi);
			if (!pJ || !json_is_object(pJ))
				continue;
			json_t* lengthJ = json_object_get(pJ, "length");
			if (lengthJ)
				patterns[pi].length = clamp((int)json_integer_value(lengthJ), 1, 64);
			json_t* tracksJ = json_object_get(pJ, "tracks");
			if (!tracksJ || !json_is_array(tracksJ))
				continue;
			size_t tCount = std::min((size_t)4, json_array_size(tracksJ));
			for (size_t ti = 0; ti < tCount; ti++) {
				json_t* tJ = json_array_get(tracksJ, ti);
				if (!tJ || !json_is_object(tJ))
					continue;
				json_t* stepsJ = json_object_get(tJ, "steps");
				if (!stepsJ || !json_is_array(stepsJ))
					continue;
				size_t sCount = std::min((size_t)64, json_array_size(stepsJ));
				for (size_t si = 0; si < sCount; si++) {
					json_t* sJ = json_array_get(stepsJ, si);
					if (!sJ || !json_is_object(sJ))
						continue;
					json_t* noteJ = json_object_get(sJ, "note");
					json_t* gateJ = json_object_get(sJ, "gate");
					json_t* velJ = json_object_get(sJ, "velocity");
					json_t* probJ = json_object_get(sJ, "probability");
					json_t* ratchetJ = json_object_get(sJ, "ratchet");
					json_t* nudgeJ = json_object_get(sJ, "nudge");
					json_t* accentJ = json_object_get(sJ, "accent");
					json_t* gateLengthJ = json_object_get(sJ, "gateLength");
					if (noteJ) patterns[pi].tracks[ti].steps[si].note = clamp((int)json_integer_value(noteJ), 0, 127);
					if (gateJ) patterns[pi].tracks[ti].steps[si].gate = json_boolean_value(gateJ);
					if (velJ) patterns[pi].tracks[ti].steps[si].velocity = clamp((int)json_integer_value(velJ), 0, 127);
					if (probJ) patterns[pi].tracks[ti].steps[si].probability = clamp((int)json_integer_value(probJ), 0, 100);
					if (ratchetJ) patterns[pi].tracks[ti].steps[si].ratchet = clamp((int)json_integer_value(ratchetJ), 1, 8);
					if (nudgeJ) patterns[pi].tracks[ti].steps[si].nudge = clamp((int)json_integer_value(nudgeJ), -12, 12);
					if (accentJ) patterns[pi].tracks[ti].steps[si].accent = json_boolean_value(accentJ);
					if (gateLengthJ) patterns[pi].tracks[ti].steps[si].gateLength = clamp((int)json_integer_value(gateLengthJ), 0, 6400);
				}
			}
		}
		lastPatternIndexForLength = -1;
		lastEditTrack = -1;
		lastEditStep = -1;
		lastEditPattern = -1;
		for (int t = 0; t < 4; t++) {
			const TrackerStep& s0 = currentPattern().tracks[t].steps[0];
			int v = clamp(s0.velocity, 0, 127);
			if (s0.accent)
				v = clamp(v + 30, 0, 127);
			latchedVelocity[t] = v;
			heldPitchMidi[t] = clamp(s0.note, 0, 127);
		}
		heldLengthSteps = computeEffectiveLength();
	}
};

struct TrackerDisplay : LedDisplay {
	TrackerSeq* module = nullptr;

	void drawLayer(const DrawArgs& args, int layer) override {
		if (layer != 1)
			return;
		std::shared_ptr<Font> font = APP->window->loadFont(asset::system("res/fonts/ShareTechMono-Regular.ttf"));
		nvgSave(args.vg);
		nvgScissor(args.vg, 0, 0, box.size.x, box.size.y);

		// background
		nvgBeginPath(args.vg);
		nvgRect(args.vg, 0, 0, box.size.x, box.size.y);
		nvgFillColor(args.vg, nvgRGB(18, 18, 18));
		nvgFill(args.vg);

		if (!module) {
			nvgRestore(args.vg);
			return;
		}

		TrackerSeq* m = module;
		int pattern = 0, track = 0, editStep = 0, playStep = 0, length = 16;
		std::array<TrackerStep, 64> steps{};
		{
			std::lock_guard<std::recursive_mutex> lock(m->dataMutex);
			pattern = m->currentPatternIndex();
			track = clamp((int)std::round(m->params[TrackerSeq::EDIT_TRACK_PARAM].getValue()) - 1, 0, 3);
			editStep = clamp((int)std::round(m->params[TrackerSeq::EDIT_STEP_PARAM].getValue()) - 1, 0, 63);
			playStep = clamp(m->playStep, 0, 63);
			length = clamp(m->patterns[pattern].length, 1, 64);
			steps = m->patterns[pattern].tracks[track].steps;
		}

		if (font) {
			nvgFontFaceId(args.vg, font->handle);
			nvgTextLetterSpacing(args.vg, 0.0f);
		}
		nvgFontSize(args.vg, 10);
		nvgFillColor(args.vg, nvgRGB(220, 220, 220));
		char header[96];
		int bar = (editStep / 16) + 1;
		snprintf(header, sizeof(header), "P%02d T%d B%d LEN %02d", pattern + 1, track + 1, bar, length);
		nvgText(args.vg, 4, 12, header, NULL);

		// Show 16 rows window around edit step
		int window = 16;
		int start = editStep - window / 2;
		if (start < 0) start = 0;
		if (start > 64 - window) start = 64 - window;
		float y = 24.f;
		for (int i = 0; i < window; i++) {
			int s = start + i;
			if (s >= 64) break;
			bool isPlay = (s == playStep);
			bool isEdit = (s == editStep);
			if (isPlay || isEdit) {
				nvgBeginPath(args.vg);
				nvgRect(args.vg, 2, y - 9, box.size.x - 4, 11);
				nvgFillColor(args.vg, isPlay ? nvgRGBA(60, 120, 60, 180) : nvgRGBA(60, 60, 90, 160));
				nvgFill(args.vg);
				if (isEdit) {
					nvgStrokeColor(args.vg, nvgRGB(220, 220, 120));
					nvgStrokeWidth(args.vg, 1.0f);
					nvgStroke(args.vg);
				}
			}
			char row[96];
			const auto& st = steps[s];
			std::string nn = noteName(st.note);
			// shorten note name display: C#4 (61) -> C#4
			std::string shortName = nn;
			auto paren = shortName.find(" (");
			if (paren != std::string::npos) shortName = shortName.substr(0, paren);
			snprintf(row, sizeof(row), "%02d %-4s %s v%3d p%3d", s + 1, shortName.c_str(), st.gate ? "ON " : "OFF", st.velocity, st.probability);
			nvgFillColor(args.vg, (s < length) ? nvgRGB(230, 230, 230) : nvgRGB(120, 120, 120));
			nvgText(args.vg, 4, y, row, NULL);
			y += 11.f;
		}

		nvgRestore(args.vg);
	}

	void step() override {
		LedDisplay::step();
	}
};

struct ReadOnlyTextField : ui::TextField {
	std::string lockedText;

	void setLockedText(const std::string& s) {
		if (lockedText == s)
			return;
		lockedText = s;
		setText(s);
	}

	void step() override {
		if (text != lockedText)
			setText(lockedText);
		ui::TextField::step();
	}

	void onSelectText(const SelectTextEvent& e) override {
		(void) e;
	}

	// Read-only status display: never become Rack's selected widget, because
	// while a ui::TextField is selected RackAccess disables its keyboard
	// commands, including Command+Enter for the module menu.
	void onButton(const ButtonEvent& e) override {
		if (e.button == GLFW_MOUSE_BUTTON_LEFT) {
			// Consuming with a NULL target makes EventState clear selectedWidget.
			e.consume(NULL);
			return;
		}
		if (e.button == GLFW_MOUSE_BUTTON_RIGHT && e.action == GLFW_PRESS) {
			// Right-clicking a read-only status display opens the module menu.
			if (ModuleWidget* mw = getAncestorOfType<ModuleWidget>()) {
				if (mw->module) {
					mw->createContextMenu();
					e.consume(this);
					return;
				}
			}
		}
		ui::TextField::onButton(e);
	}

	void onSelectKey(const SelectKeyEvent& e) override {
		// If this field was selected earlier, restore the module menu shortcut.
		bool menuKey = e.isKeyCommand(GLFW_KEY_ENTER, RACK_MOD_CTRL)
			|| e.isKeyCommand(GLFW_KEY_KP_ENTER, RACK_MOD_CTRL);
#if defined ARCH_MAC
		menuKey = menuKey || e.isKeyCommand(GLFW_KEY_ENTER, GLFW_MOD_CONTROL)
			|| e.isKeyCommand(GLFW_KEY_KP_ENTER, GLFW_MOD_CONTROL);
#endif
		if (e.action == GLFW_PRESS && menuKey) {
			APP->event->setSelectedWidget(NULL);
			if (ModuleWidget* mw = getAncestorOfType<ModuleWidget>())
				mw->createContextMenu();
			e.consume(this);
			return;
		}
		ui::TextField::onSelectKey(e);
	}
};


struct TrackerSeqWidget : ModuleWidget {
	ReadOnlyTextField* statusField = NULL;
	TrackerSeq* trackerModule = NULL;

	TrackerSeqWidget(TrackerSeq* module) {
		trackerModule = module;
		setModule(module);
		setPanel(createPanel(asset::plugin(pluginInstance, "res/TrackerSeq.svg")));

		addChild(createWidget<ScrewSilver>(Vec(RACK_GRID_WIDTH, 0)));
		addChild(createWidget<ScrewSilver>(Vec(box.size.x - 2 * RACK_GRID_WIDTH, 0)));
		addChild(createWidget<ScrewSilver>(Vec(RACK_GRID_WIDTH, RACK_GRID_HEIGHT - RACK_GRID_WIDTH)));
		addChild(createWidget<ScrewSilver>(Vec(box.size.x - 2 * RACK_GRID_WIDTH, RACK_GRID_HEIGHT - RACK_GRID_WIDTH)));

		// Inputs (grouped): clock/run/reset, then the top-row CV/triggers
		// in panel order so tab order follows the top row left-to-right.
		addInput(createInputCentered<PJ301MPort>(mm2px(Vec(10.16, 20.0)), module, TrackerSeq::CLOCK_INPUT));
		addInput(createInputCentered<PJ301MPort>(mm2px(Vec(20.32, 20.0)), module, TrackerSeq::RESET_INPUT));
		addInput(createInputCentered<PJ301MPort>(mm2px(Vec(30.48, 20.0)), module, TrackerSeq::RUN_INPUT));
		addInput(createInputCentered<PJ301MPort>(mm2px(Vec(51.12, 20.0)), module, TrackerSeq::RANDOMNESS_CV_INPUT));
		addInput(createInputCentered<PJ301MPort>(mm2px(Vec(61.28, 20.0)), module, TrackerSeq::MUTATE_TRIGGER_INPUT));
		addInput(createInputCentered<PJ301MPort>(mm2px(Vec(71.44, 20.0)), module, TrackerSeq::VELOCITY_CV_INPUT));
		addInput(createInputCentered<PJ301MPort>(mm2px(Vec(81.6, 20.0)), module, TrackerSeq::PATTERN_ADVANCE_TRIGGER_INPUT));
		addInput(createInputCentered<PJ301MPort>(mm2px(Vec(91.76, 20.0)), module, TrackerSeq::LENGTH_CV_INPUT));

		// Secondary visual display (selected track). Created before the
		// transport/clock knobs so those knobs draw and hit-test on top of it.
		// Secondary visual display (selected track)
		TrackerDisplay* display = createWidget<TrackerDisplay>(mm2px(Vec(96.0, 18.0)));
		display->box.size = mm2px(Vec(42.0, 72.0));
		display->module = module;
		addChild(display);
		// Transport / run / mute group (grouped for Rack Access tab order)
		addParam(createParamCentered<RoundBlackKnob>(mm2px(Vec(10.16, 35.0)), module, TrackerSeq::BPM_PARAM));
		addParam(createParamCentered<CKSS>(mm2px(Vec(20.32, 35.0)), module, TrackerSeq::RUN_PARAM));
		addChild(createLightCentered<MediumLight<RedLight>>(mm2px(Vec(25.0, 35.0)), module, TrackerSeq::RUN_LIGHT));
		addParam(createParamCentered<VCVButton>(mm2px(Vec(30.48, 35.0)), module, TrackerSeq::RESET_PARAM));
		addParam(createParamCentered<CKSS>(mm2px(Vec(43.0, 35.0)), module, TrackerSeq::TRACK1_MUTE_PARAM));
		addParam(createParamCentered<CKSS>(mm2px(Vec(51.0, 35.0)), module, TrackerSeq::TRACK1_SOLO_PARAM));
		addParam(createParamCentered<CKSS>(mm2px(Vec(59.0, 35.0)), module, TrackerSeq::TRACK2_MUTE_PARAM));
		addParam(createParamCentered<CKSS>(mm2px(Vec(67.0, 35.0)), module, TrackerSeq::TRACK2_SOLO_PARAM));
		addParam(createParamCentered<CKSS>(mm2px(Vec(75.0, 35.0)), module, TrackerSeq::TRACK3_MUTE_PARAM));
		addParam(createParamCentered<CKSS>(mm2px(Vec(83.0, 35.0)), module, TrackerSeq::TRACK3_SOLO_PARAM));
		addParam(createParamCentered<CKSS>(mm2px(Vec(91.0, 35.0)), module, TrackerSeq::TRACK4_MUTE_PARAM));
		addParam(createParamCentered<CKSS>(mm2px(Vec(99.0, 35.0)), module, TrackerSeq::TRACK4_SOLO_PARAM));

		// Clock settings (global Gate Length lives in the step editor block)
		addParam(createParamCentered<RoundBlackKnob>(mm2px(Vec(107.0, 35.0)), module, TrackerSeq::CLOCK_SOURCE_PARAM));
		addParam(createParamCentered<RoundBlackKnob>(mm2px(Vec(117.0, 35.0)), module, TrackerSeq::CLOCK_DIVISION_PARAM));
		addParam(createParamCentered<RoundBlackKnob>(mm2px(Vec(127.0, 35.0)), module, TrackerSeq::EXT_CLOCK_RES_PARAM));
		addParam(createParamCentered<RoundBlackKnob>(mm2px(Vec(137.0, 35.0)), module, TrackerSeq::SWING_PARAM));


		// Track mute/solo (performance group after transport/clock)

		// Pattern / selection group
		addParam(createParamCentered<RoundBlackKnob>(mm2px(Vec(10.16, 55.0)), module, TrackerSeq::PATTERN_PARAM));
		addParam(createParamCentered<RoundBlackKnob>(mm2px(Vec(20.32, 55.0)), module, TrackerSeq::LENGTH_PARAM));
		addParam(createParamCentered<RoundBlackKnob>(mm2px(Vec(30.48, 55.0)), module, TrackerSeq::EDIT_TRACK_PARAM));
		addParam(createParamCentered<RoundBlackKnob>(mm2px(Vec(43.0, 55.0)), module, TrackerSeq::EDIT_STEP_PARAM));
		addParam(createParamCentered<RoundBlackKnob>(mm2px(Vec(55.0, 55.0)), module, TrackerSeq::EDIT_BAR_PARAM));

		// Status text field (tabbable, read-only): current pattern/track/bar/step/length/note.
		// Sits over the canvas display header area at the top right.
		statusField = createWidget<ReadOnlyTextField>(mm2px(Vec(63.0, 55.0)));
		statusField->box.size = mm2px(Vec(33.0, 7.0));
		statusField->placeholder = "Current step";
		statusField->setLockedText(module ? module->getStatusText() : "Pattern 1 Track 1 Bar 1 Step 1 Length 16 Note C4");
		addChild(statusField);

		// 16 gate switches for selected bar/track (RackAccess-friendly)
		for (int i = 0; i < 16; i++) {
			float x = 10.16f + (i % 8) * 8.0f;
			float y = 63.5f + (i / 8) * 6.5f;
			addParam(createParamCentered<CKSS>(mm2px(Vec(x, y)), module, TrackerSeq::STEP_GATE_BUTTON_PARAM + i));
		}

		// Focused-step editor (aliases only; globals live in transport/performance groups)
		addParam(createParamCentered<RoundBlackKnob>(mm2px(Vec(10.16, 75.0)), module, TrackerSeq::NOTE_PARAM));
		addParam(createParamCentered<CKSS>(mm2px(Vec(20.32, 75.0)), module, TrackerSeq::GATE_PARAM));
		addParam(createParamCentered<RoundBlackKnob>(mm2px(Vec(30.48, 75.0)), module, TrackerSeq::GATE_LENGTH_PARAM));
		addParam(createParamCentered<RoundBlackKnob>(mm2px(Vec(43.0, 75.0)), module, TrackerSeq::STEP_GATE_LENGTH_PARAM));
		addParam(createParamCentered<RoundBlackKnob>(mm2px(Vec(55.0, 75.0)), module, TrackerSeq::VELOCITY_PARAM));
		addParam(createParamCentered<RoundBlackKnob>(mm2px(Vec(67.0, 75.0)), module, TrackerSeq::PROBABILITY_PARAM));
		addParam(createParamCentered<RoundBlackKnob>(mm2px(Vec(79.0, 75.0)), module, TrackerSeq::RANDOMNESS_PARAM));
		addParam(createParamCentered<RoundBlackKnob>(mm2px(Vec(91.0, 75.0)), module, TrackerSeq::RATCHET_PARAM));
		addParam(createParamCentered<RoundBlackKnob>(mm2px(Vec(103.0, 75.0)), module, TrackerSeq::NUDGE_PARAM));
		addParam(createParamCentered<CKSS>(mm2px(Vec(115.0, 75.0)), module, TrackerSeq::ACCENT_PARAM));
		addParam(createParamCentered<RoundBlackKnob>(mm2px(Vec(127.0, 75.0)), module, TrackerSeq::CONDITION_PARAM));


		// Quantize / transpose group
		addParam(createParamCentered<CKSS>(mm2px(Vec(10.16, 92.0)), module, TrackerSeq::QUANTIZE_PARAM));
		addParam(createParamCentered<RoundBlackKnob>(mm2px(Vec(20.32, 92.0)), module, TrackerSeq::SCALE_PARAM));
		addParam(createParamCentered<RoundBlackKnob>(mm2px(Vec(30.48, 92.0)), module, TrackerSeq::ROOT_PARAM));
		addParam(createParamCentered<VCVButton>(mm2px(Vec(43.0, 92.0)), module, TrackerSeq::POST_SCALE_PARAM));
		addParam(createParamCentered<VCVButton>(mm2px(Vec(55.0, 92.0)), module, TrackerSeq::FIXED_VELOCITY_PARAM));
		addParam(createParamCentered<CKSS>(mm2px(Vec(67.0, 92.0)), module, TrackerSeq::FIXED_VELOCITY_MODE_PARAM));
		addParam(createParamCentered<RoundBlackKnob>(mm2px(Vec(79.0, 92.0)), module, TrackerSeq::TRANSPOSE_PARAM));
		addParam(createParamCentered<CKSS>(mm2px(Vec(91.0, 92.0)), module, TrackerSeq::TRANSPOSE_UNIT_PARAM));
		addParam(createParamCentered<RoundBlackKnob>(mm2px(Vec(103.0, 92.0)), module, TrackerSeq::TRANSPOSE_TARGET_PARAM));
		addParam(createParamCentered<VCVButton>(mm2px(Vec(115.0, 92.0)), module, TrackerSeq::APPLY_TRANSPOSE_PARAM));
		addParam(createParamCentered<VCVButton>(mm2px(Vec(127.0, 92.0)), module, TrackerSeq::APPLY_TRANSPOSE_PATTERN_PARAM));

		// CV inputs group
		addInput(createInputCentered<PJ301MPort>(mm2px(Vec(10.16, 103.0)), module, TrackerSeq::NOTE_CV_INPUT));
		addInput(createInputCentered<PJ301MPort>(mm2px(Vec(20.32, 103.0)), module, TrackerSeq::GATE_CV_INPUT));
		addInput(createInputCentered<PJ301MPort>(mm2px(Vec(30.48, 103.0)), module, TrackerSeq::PROBABILITY_CV_INPUT));
		addInput(createInputCentered<PJ301MPort>(mm2px(Vec(43.0, 103.0)), module, TrackerSeq::RATCHET_CV_INPUT));
		addInput(createInputCentered<PJ301MPort>(mm2px(Vec(55.0, 103.0)), module, TrackerSeq::NUDGE_CV_INPUT));
		addInput(createInputCentered<PJ301MPort>(mm2px(Vec(67.0, 103.0)), module, TrackerSeq::GATE_LENGTH_CV_INPUT));
		addInput(createInputCentered<PJ301MPort>(mm2px(Vec(79.0, 103.0)), module, TrackerSeq::FILL_CV_INPUT));
		addInput(createInputCentered<PJ301MPort>(mm2px(Vec(91.0, 103.0)), module, TrackerSeq::CONDITION_CV_INPUT));
		addInput(createInputCentered<PJ301MPort>(mm2px(Vec(103.16, 103.0)), module, TrackerSeq::SWING_CV_INPUT));


		// Outputs (Track 1-4 Pitch/Gate/Velocity)
		float y = 108.0f;
		for (int t = 0; t < 4; t++) {
			float xPitch = 50.0f + t * 10.16f;
			addOutput(createOutputCentered<PJ301MPort>(mm2px(Vec(xPitch, y)), module, TrackerSeq::TRACK1_PITCH_OUTPUT + t * 3));
			addOutput(createOutputCentered<PJ301MPort>(mm2px(Vec(xPitch, y + 8.0f)), module, TrackerSeq::TRACK1_GATE_OUTPUT + t * 3));
			addOutput(createOutputCentered<PJ301MPort>(mm2px(Vec(xPitch, y + 16.0f)), module, TrackerSeq::TRACK1_VEL_OUTPUT + t * 3));
		}
		// Utility outputs (End of Pattern lives here at the end, not with the top inputs)
		addOutput(createOutputCentered<PJ301MPort>(mm2px(Vec(91.44f, y)), module, TrackerSeq::RUN_OUTPUT));
		addOutput(createOutputCentered<PJ301MPort>(mm2px(Vec(101.6f, y)), module, TrackerSeq::STEP_OUTPUT));
		addOutput(createOutputCentered<PJ301MPort>(mm2px(Vec(111.76f, y)), module, TrackerSeq::CLOCK_OUT_OUTPUT));
		addOutput(createOutputCentered<PJ301MPort>(mm2px(Vec(121.92f, y)), module, TrackerSeq::EOP_OUTPUT));
	}

	void step() override {
		ModuleWidget::step();
		if (statusField && trackerModule) {
			std::string s = trackerModule->getStatusText();
			if (s != statusField->lockedText)
				statusField->setLockedText(s);
		}
	}

	void appendContextMenu(Menu* menu) override {
		TrackerSeq* module = dynamic_cast<TrackerSeq*>(this->module);
		if (!module)
			return;

		int track = clamp((int)std::round(module->params[TrackerSeq::EDIT_TRACK_PARAM].getValue()), 1, 4);
		int step = clamp((int)std::round(module->params[TrackerSeq::EDIT_STEP_PARAM].getValue()), 1, 64);
		int pattern = clamp((int)std::round(module->params[TrackerSeq::PATTERN_PARAM].getValue()), 1, 16);
		int bar = ((step - 1) / 16) + 1;

		menu->addChild(new MenuSeparator);

		struct ClearStepItem : MenuItem { TrackerSeq* module; void onAction(const event::Action& e) override { module->pushHistory("Clear selected step", [this](){ module->clearSelectedStep(); }); } };
		struct CopyStepItem : MenuItem { TrackerSeq* module; void onAction(const event::Action& e) override { module->copySelectedStep(); } };
		struct PasteStepItem : MenuItem { TrackerSeq* module; void onAction(const event::Action& e) override { module->pushHistory("Paste step", [this](){ module->pasteSelectedStep(); }); } };
		struct ClearTrackItem : MenuItem { TrackerSeq* module; void onAction(const event::Action& e) override { module->pushHistory("Clear selected track", [this](){ module->clearSelectedTrack(); }); } };
		struct ClearBarItem : MenuItem { TrackerSeq* module; void onAction(const event::Action& e) override { module->pushHistory("Clear bar", [this](){ module->clearSelectedBar(); }); } };
		struct ClearPatternItem : MenuItem { TrackerSeq* module; void onAction(const event::Action& e) override { module->pushHistory("Clear current pattern", [this](){ module->clearCurrentPattern(); }); } };
		struct CopyPatternItem : MenuItem { TrackerSeq* module; void onAction(const event::Action& e) override { module->copyCurrentPattern(); } };
		struct PastePatternItem : MenuItem { TrackerSeq* module; void onAction(const event::Action& e) override { module->pushHistory("Paste pattern", [this](){ module->pasteCurrentPattern(); }); } };
		struct CopyTrackItem : MenuItem { TrackerSeq* module; void onAction(const event::Action& e) override { module->copySelectedTrack(); } };
		struct PasteTrackItem : MenuItem { TrackerSeq* module; void onAction(const event::Action& e) override { module->pushHistory("Paste track", [this](){ module->pasteSelectedTrack(); }); } };
		struct CopyBarItem : MenuItem { TrackerSeq* module; void onAction(const event::Action& e) override { module->copySelectedBar(); } };
		struct CutBarItem : MenuItem { TrackerSeq* module; void onAction(const event::Action& e) override { module->pushHistory("Cut bar", [this](){ module->cutSelectedBar(); }); } };
		struct PasteBarItem : MenuItem { TrackerSeq* module; void onAction(const event::Action& e) override { module->pushHistory("Paste bar", [this](){ module->pasteSelectedBar(); }); } };
		struct CopyBarAllTracksItem : MenuItem { TrackerSeq* module; void onAction(const event::Action& e) override { module->copySelectedBarAllTracks(); } };
		struct PasteBarAllTracksItem : MenuItem { TrackerSeq* module; void onAction(const event::Action& e) override { module->pushHistory("Paste bar (all tracks)", [this](){ module->pasteSelectedBarAllTracks(); }); } };
		struct FillBarRollItem : MenuItem { TrackerSeq* module; void onAction(const event::Action& e) override { module->pushHistory("Fill bar with jungle roll", [this](){ module->fillBarWithRoll(); }); } };
		struct GhostNotesItem : MenuItem { TrackerSeq* module; void onAction(const event::Action& e) override { module->pushHistory("Add ghost notes to bar", [this](){ module->addGhostNotesToBar(); }); } };
		struct ClearGhostStepItem : MenuItem { TrackerSeq* module; void onAction(const event::Action& e) override { module->pushHistory("Clear ghost notes from step", [this](){ module->clearGhostNotesFromSelectedStep(); }); } };
		struct ClearGhostBarItem : MenuItem { TrackerSeq* module; void onAction(const event::Action& e) override { module->pushHistory("Clear ghost notes from bar", [this](){ module->clearGhostNotesFromSelectedBar(); }); } };
		struct Euclid4Item : MenuItem { TrackerSeq* module; void onAction(const event::Action& e) override { module->pushHistory("Euclidean fill bar (4 hits)", [this](){ module->euclideanFillBar(4, 0); }); } };
		struct Euclid8Item : MenuItem { TrackerSeq* module; void onAction(const event::Action& e) override { module->pushHistory("Euclidean fill bar (8 hits)", [this](){ module->euclideanFillBar(8, 0); }); } };
		struct EuclidMelodic4Item : MenuItem { TrackerSeq* module; void onAction(const event::Action& e) override { module->pushHistory("Euclidean melodic fill bar (4 hits)", [this](){ module->euclideanMelodicFillBar(4, 0); }); } };
		struct EuclidMelodic8Item : MenuItem { TrackerSeq* module; void onAction(const event::Action& e) override { module->pushHistory("Euclidean melodic fill bar (8 hits)", [this](){ module->euclideanMelodicFillBar(8, 0); }); } };
		struct JungleItem : MenuItem { TrackerSeq* module; void onAction(const event::Action& e) override { module->pushHistory("Generate jungle pattern", [this](){ module->generateJunglePattern(); }); } };
		struct MutateItem : MenuItem { TrackerSeq* module; void onAction(const event::Action& e) override { module->pushHistory("Mutate bar", [this](){ module->mutateBar(); }); } };
		struct HumanizeItem : MenuItem { TrackerSeq* module; void onAction(const event::Action& e) override { module->pushHistory("Humanize bar", [this](){ module->humanizeBar(); }); } };
		struct RandProbItem : MenuItem { TrackerSeq* module; void onAction(const event::Action& e) override { module->pushHistory("Randomize probabilities (bar)", [this](){ module->randomizeProbabilitiesBar(); }); } };
		struct RandRatchetItem : MenuItem { TrackerSeq* module; void onAction(const event::Action& e) override { module->pushHistory("Randomize ratchets (bar)", [this](){ module->randomizeRatchetsBar(); }); } };
		struct ClearAccentsItem : MenuItem { TrackerSeq* module; void onAction(const event::Action& e) override { module->pushHistory("Clear accents (bar)", [this](){ module->clearAccentsBar(); }); } };
		struct ClearNudgesItem : MenuItem { TrackerSeq* module; void onAction(const event::Action& e) override { module->pushHistory("Clear nudges (bar)", [this](){ module->clearNudgesBar(); }); } };
		struct ClearRatchetsItem : MenuItem { TrackerSeq* module; void onAction(const event::Action& e) override { module->pushHistory("Clear ratchets (bar)", [this](){ module->clearRatchetsBar(); }); } };
		struct FillEvery4Item : MenuItem { TrackerSeq* module; void onAction(const event::Action& e) override { module->pushHistory("Fill every 4 steps", [this](){ module->fillEveryNSteps(4); }); } };
		struct FillEvery2Item : MenuItem { TrackerSeq* module; void onAction(const event::Action& e) override { module->pushHistory("Fill every 2 steps", [this](){ module->fillEveryNSteps(2); }); } };
		struct MelodyScaleItem : MenuItem { TrackerSeq* module; void onAction(const event::Action& e) override { module->pushHistory("Generate melody (scale)", [this](){ module->generateMelodyInScale(); }); } };
		struct MelodyArpItem : MenuItem { TrackerSeq* module; void onAction(const event::Action& e) override { module->pushHistory("Generate arp melody", [this](){ module->generateArpMelody(); }); } };
		struct TransposeStepUp1 : MenuItem { TrackerSeq* module; void onAction(const event::Action& e) override { module->pushHistory("Transpose step +1 semitone", [this](){ module->transposeStep(1); }); } };
		struct TransposeStepDown1 : MenuItem { TrackerSeq* module; void onAction(const event::Action& e) override { module->pushHistory("Transpose step -1 semitone", [this](){ module->transposeStep(-1); }); } };
		struct TransposeStepUp12 : MenuItem { TrackerSeq* module; void onAction(const event::Action& e) override { module->pushHistory("Transpose step +1 octave", [this](){ module->transposeStep(12); }); } };
		struct TransposeStepDown12 : MenuItem { TrackerSeq* module; void onAction(const event::Action& e) override { module->pushHistory("Transpose step -1 octave", [this](){ module->transposeStep(-12); }); } };
		struct TransposeBarUp1 : MenuItem { TrackerSeq* module; void onAction(const event::Action& e) override { module->pushHistory("Transpose bar +1 semitone", [this](){ module->transposeBar(1); }); } };
		struct TransposeBarDown1 : MenuItem { TrackerSeq* module; void onAction(const event::Action& e) override { module->pushHistory("Transpose bar -1 semitone", [this](){ module->transposeBar(-1); }); } };
		struct TransposeBarUp12 : MenuItem { TrackerSeq* module; void onAction(const event::Action& e) override { module->pushHistory("Transpose bar +1 octave", [this](){ module->transposeBar(12); }); } };
		struct TransposeBarDown12 : MenuItem { TrackerSeq* module; void onAction(const event::Action& e) override { module->pushHistory("Transpose bar -1 octave", [this](){ module->transposeBar(-12); }); } };
		struct TransposePatternUp1 : MenuItem { TrackerSeq* module; void onAction(const event::Action& e) override { module->pushHistory("Transpose pattern +1 semitone", [this](){ module->transposePattern(1); }); } };
		struct TransposePatternDown1 : MenuItem { TrackerSeq* module; void onAction(const event::Action& e) override { module->pushHistory("Transpose pattern -1 semitone", [this](){ module->transposePattern(-1); }); } };
		struct TransposePatternUp12 : MenuItem { TrackerSeq* module; void onAction(const event::Action& e) override { module->pushHistory("Transpose pattern +1 octave", [this](){ module->transposePattern(12); }); } };
		struct TransposePatternDown12 : MenuItem { TrackerSeq* module; void onAction(const event::Action& e) override { module->pushHistory("Transpose pattern -1 octave", [this](){ module->transposePattern(-12); }); } };
		struct TransposeTrackUp1 : MenuItem { TrackerSeq* module; void onAction(const event::Action& e) override { module->pushHistory("Transpose track +1 semitone", [this](){ module->transposeTrack(1); }); } };
		struct TransposeTrackDown1 : MenuItem { TrackerSeq* module; void onAction(const event::Action& e) override { module->pushHistory("Transpose track -1 semitone", [this](){ module->transposeTrack(-1); }); } };
		struct TransposeTrackUp12 : MenuItem { TrackerSeq* module; void onAction(const event::Action& e) override { module->pushHistory("Transpose track +1 octave", [this](){ module->transposeTrack(12); }); } };
		struct TransposeTrackDown12 : MenuItem { TrackerSeq* module; void onAction(const event::Action& e) override { module->pushHistory("Transpose track -1 octave", [this](){ module->transposeTrack(-12); }); } };
		struct ApplyTransposeStep : MenuItem { TrackerSeq* module; void onAction(const event::Action& e) override { module->pushHistory("Apply transpose to step", [this](){ module->transposeStep(module->transposeSemitonesFromParams()); }); } };
		struct ApplyTransposeBar : MenuItem { TrackerSeq* module; void onAction(const event::Action& e) override { module->pushHistory("Apply transpose to bar", [this](){ module->transposeBar(module->transposeSemitonesFromParams()); }); } };
		struct ApplyTransposeTrack : MenuItem { TrackerSeq* module; void onAction(const event::Action& e) override { module->pushHistory("Apply transpose to track", [this](){ module->transposeTrack(module->transposeSemitonesFromParams()); }); } };
		struct ApplyTransposePattern : MenuItem { TrackerSeq* module; void onAction(const event::Action& e) override { module->pushHistory("Apply transpose to pattern", [this](){ module->transposePattern(module->transposeSemitonesFromParams()); }); } };
		struct RandomizeTrackItem : MenuItem { TrackerSeq* module; void onAction(const event::Action& e) override { module->pushHistory("Randomize selected track", [this](){ module->randomizeSelectedTrack(); }); } };
		struct RandomizePatternItem : MenuItem { TrackerSeq* module; void onAction(const event::Action& e) override { module->pushHistory("Randomize current pattern", [this](){ module->randomizeCurrentPattern(); }); } };

		auto* copyStep = new CopyStepItem;
		copyStep->text = "Copy selected step (Track " + std::to_string(track) + ", Step " + std::to_string(step) + ")";
		copyStep->module = module;
		menu->addChild(copyStep);

		auto* pasteStep = new PasteStepItem;
		pasteStep->text = "Paste step to selected step";
		pasteStep->module = module;
		pasteStep->disabled = !TrackerSeq::clipboardHasStep();
		menu->addChild(pasteStep);

		auto* clearStep = new ClearStepItem;
		clearStep->text = "Clear selected step (Track " + std::to_string(track) + ", Step " + std::to_string(step) + ")";
		clearStep->module = module;
		menu->addChild(clearStep);

		auto* clearTrack = new ClearTrackItem;
		clearTrack->text = "Clear selected track (Track " + std::to_string(track) + ")";
		clearTrack->module = module;
		menu->addChild(clearTrack);

		auto* clearBar = new ClearBarItem;
		clearBar->text = "Clear bar (Track " + std::to_string(track) + ", Bar " + std::to_string(bar) + ")";
		clearBar->module = module;
		menu->addChild(clearBar);

		auto* clearPattern = new ClearPatternItem;
		clearPattern->text = "Clear current pattern (Pattern " + std::to_string(pattern) + ")";
		clearPattern->module = module;
		menu->addChild(clearPattern);

		menu->addChild(new MenuSeparator);

		auto* copyBar = new CopyBarItem;
		copyBar->text = "Copy bar (Track " + std::to_string(track) + ", Bar " + std::to_string(bar) + ", 16 steps)";
		copyBar->module = module;
		menu->addChild(copyBar);

		auto* cutBar = new CutBarItem;
		cutBar->text = "Cut bar (Track " + std::to_string(track) + ", Bar " + std::to_string(bar) + ", 16 steps)";
		cutBar->module = module;
		menu->addChild(cutBar);

		auto* pasteBar = new PasteBarItem;
		pasteBar->text = "Paste bar to selected track/bar";
		pasteBar->module = module;
		pasteBar->disabled = !TrackerSeq::clipboardHasBar();
		menu->addChild(pasteBar);

		auto* copyBarAll = new CopyBarAllTracksItem;
		copyBarAll->text = "Copy bar (All tracks, Bar " + std::to_string(bar) + ", 16 steps)";
		copyBarAll->module = module;
		menu->addChild(copyBarAll);

		auto* pasteBarAll = new PasteBarAllTracksItem;
		pasteBarAll->text = "Paste bar to selected bar (All tracks)";
		pasteBarAll->module = module;
		pasteBarAll->disabled = !TrackerSeq::clipboardHasAllTracksBar();
		menu->addChild(pasteBarAll);

		menu->addChild(new MenuSeparator);

		auto* fillRoll = new FillBarRollItem;
		fillRoll->text = "Fill bar with jungle roll (Track " + std::to_string(track) + ", Bar " + std::to_string(bar) + ")";
		fillRoll->module = module;
		menu->addChild(fillRoll);

		auto* ghost = new GhostNotesItem;
		ghost->text = "Add ghost notes to bar (Track " + std::to_string(track) + ", Bar " + std::to_string(bar) + ")";
		ghost->module = module;
		menu->addChild(ghost);

		auto* clearGhostStep = new ClearGhostStepItem;
		clearGhostStep->text = "Clear ghost notes from step (Track " + std::to_string(track) + ", Step " + std::to_string(step) + ")";
		clearGhostStep->module = module;
		menu->addChild(clearGhostStep);

		auto* clearGhostBar = new ClearGhostBarItem;
		clearGhostBar->text = "Clear ghost notes from bar (Track " + std::to_string(track) + ", Bar " + std::to_string(bar) + ")";
		clearGhostBar->module = module;
		menu->addChild(clearGhostBar);

		menu->addChild(new MenuSeparator);

		auto* euclid4 = new Euclid4Item;
		euclid4->text = "Euclidean fill bar (4 hits, rotate 0)";
		euclid4->module = module;
		menu->addChild(euclid4);

		auto* euclid8 = new Euclid8Item;
		euclid8->text = "Euclidean fill bar (8 hits, rotate 0)";
		euclid8->module = module;
		menu->addChild(euclid8);

		auto* euclidMel4 = new EuclidMelodic4Item;
		euclidMel4->text = "Euclidean melodic fill bar (4 hits, varied pitches)";
		euclidMel4->module = module;
		menu->addChild(euclidMel4);

		auto* euclidMel8 = new EuclidMelodic8Item;
		euclidMel8->text = "Euclidean melodic fill bar (8 hits, varied pitches)";
		euclidMel8->module = module;
		menu->addChild(euclidMel8);

		auto* jungle = new JungleItem;
		jungle->text = "Generate jungle pattern (selected track, current bar)";
		jungle->module = module;
		menu->addChild(jungle);

		auto* mutate = new MutateItem;
		mutate->text = "Mutate bar (small random changes)";
		mutate->module = module;
		menu->addChild(mutate);

		auto* humanize = new HumanizeItem;
		humanize->text = "Humanize bar (velocity/nudge)";
		humanize->module = module;
		menu->addChild(humanize);

		auto* randProb = new RandProbItem;
		randProb->text = "Randomize probabilities only (bar)";
		randProb->module = module;
		menu->addChild(randProb);

		auto* randRatchet = new RandRatchetItem;
		randRatchet->text = "Randomize ratchets only (bar)";
		randRatchet->module = module;
		menu->addChild(randRatchet);

		auto* clearAcc = new ClearAccentsItem;
		clearAcc->text = "Clear accents (bar)";
		clearAcc->module = module;
		menu->addChild(clearAcc);

		auto* clearNudge = new ClearNudgesItem;
		clearNudge->text = "Clear nudges (bar)";
		clearNudge->module = module;
		menu->addChild(clearNudge);

		auto* clearRat = new ClearRatchetsItem;
		clearRat->text = "Clear ratchets (bar)";
		clearRat->module = module;
		menu->addChild(clearRat);

		auto* fill4 = new FillEvery4Item;
		fill4->text = "Fill every 4 steps (bar)";
		fill4->module = module;
		menu->addChild(fill4);

		auto* fill2 = new FillEvery2Item;
		fill2->text = "Fill every 2 steps (bar)";
		fill2->module = module;
		menu->addChild(fill2);

		menu->addChild(new MenuSeparator);

		auto* melScale = new MelodyScaleItem;
		melScale->text = "Generate melody in scale (bar)";
		melScale->module = module;
		menu->addChild(melScale);

		auto* melArp = new MelodyArpItem;
		melArp->text = "Generate arp melody in scale (bar)";
		melArp->module = module;
		menu->addChild(melArp);

		menu->addChild(new MenuSeparator);

		menu->addChild(createMenuLabel("Transpose"));
		auto* t1 = new TransposeStepUp1(); t1->text = "Transpose selected step +1 semitone"; t1->module = module; menu->addChild(t1);
		auto* t2 = new TransposeStepDown1(); t2->text = "Transpose selected step -1 semitone"; t2->module = module; menu->addChild(t2);
		auto* t3 = new TransposeStepUp12(); t3->text = "Transpose selected step +1 octave"; t3->module = module; menu->addChild(t3);
		auto* t4 = new TransposeStepDown12(); t4->text = "Transpose selected step -1 octave"; t4->module = module; menu->addChild(t4);
		auto* t5 = new TransposeBarUp1(); t5->text = "Transpose selected bar +1 semitone"; t5->module = module; menu->addChild(t5);
		auto* t6 = new TransposeBarDown1(); t6->text = "Transpose selected bar -1 semitone"; t6->module = module; menu->addChild(t6);
		auto* t7 = new TransposeBarUp12(); t7->text = "Transpose selected bar +1 octave"; t7->module = module; menu->addChild(t7);
		auto* t8 = new TransposeBarDown12(); t8->text = "Transpose selected bar -1 octave"; t8->module = module; menu->addChild(t8);
		auto* t9 = new TransposePatternUp1(); t9->text = "Transpose current pattern +1 semitone"; t9->module = module; menu->addChild(t9);
		auto* t10 = new TransposePatternDown1(); t10->text = "Transpose current pattern -1 semitone"; t10->module = module; menu->addChild(t10);
		auto* t11 = new TransposePatternUp12(); t11->text = "Transpose current pattern +1 octave"; t11->module = module; menu->addChild(t11);
		auto* t12 = new TransposePatternDown12(); t12->text = "Transpose current pattern -1 octave"; t12->module = module; menu->addChild(t12);
		auto* t13 = new TransposeTrackUp1(); t13->text = "Transpose selected track +1 semitone"; t13->module = module; menu->addChild(t13);
		auto* t14 = new TransposeTrackDown1(); t14->text = "Transpose selected track -1 semitone"; t14->module = module; menu->addChild(t14);
		auto* t15 = new TransposeTrackUp12(); t15->text = "Transpose selected track +1 octave"; t15->module = module; menu->addChild(t15);
		auto* t16 = new TransposeTrackDown12(); t16->text = "Transpose selected track -1 octave"; t16->module = module; menu->addChild(t16);
		auto* t17 = new ApplyTransposeStep(); t17->text = "Apply transpose amount to selected step"; t17->module = module; menu->addChild(t17);
		auto* t18 = new ApplyTransposeBar(); t18->text = "Apply transpose amount to selected bar"; t18->module = module; menu->addChild(t18);
		auto* t19 = new ApplyTransposeTrack(); t19->text = "Apply transpose amount to selected track"; t19->module = module; menu->addChild(t19);
		auto* t20 = new ApplyTransposePattern(); t20->text = "Apply transpose amount to current pattern"; t20->module = module; menu->addChild(t20);

		menu->addChild(new MenuSeparator);

		auto* copyTrack = new CopyTrackItem;
		copyTrack->text = "Copy selected track (Track " + std::to_string(track) + ")";
		copyTrack->module = module;
		menu->addChild(copyTrack);

		auto* pasteTrack = new PasteTrackItem;
		pasteTrack->text = "Paste track to selected track";
		pasteTrack->module = module;
		pasteTrack->disabled = !TrackerSeq::clipboardHasTrack();
		menu->addChild(pasteTrack);

		auto* copyPattern = new CopyPatternItem;
		copyPattern->text = "Copy current pattern (Pattern " + std::to_string(pattern) + ")";
		copyPattern->module = module;
		menu->addChild(copyPattern);

		auto* pastePattern = new PastePatternItem;
		pastePattern->text = "Paste pattern to current";
		pastePattern->module = module;
		pastePattern->disabled = !TrackerSeq::clipboardHasPattern();
		menu->addChild(pastePattern);

		menu->addChild(new MenuSeparator);

		auto* randomizeTrack = new RandomizeTrackItem;
		randomizeTrack->text = "Randomize selected track (Track " + std::to_string(track) + ")";
		randomizeTrack->module = module;
		menu->addChild(randomizeTrack);

		auto* randomizePattern = new RandomizePatternItem;
		randomizePattern->text = "Randomize current pattern (Pattern " + std::to_string(pattern) + ")";
		randomizePattern->module = module;
		menu->addChild(randomizePattern);
	}
};

Model* modelTrackerSeq = createModel<TrackerSeq, TrackerSeqWidget>("TrackerSeq");
