#include "Synth/PianobookSampler.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace aether_ambient {
namespace {

constexpr float kPi = 3.14159265358979323846f;

int parseNoteNumber (const juce::String& text, int fallback) noexcept
{
    const auto trimmed = text.trim();
    if (trimmed.isEmpty())
        return fallback;

    // Pure integer (e.g. "60")
    if (trimmed.containsOnly ("-0123456789"))
        return std::clamp (trimmed.getIntValue(), 0, 127);

    // Note name (e.g. "C3", "F#4", "Bb2", "C-1") -> Decent Sampler convention: C3 = 60
    const auto upper = trimmed.toUpperCase();
    int pc = -1;
    switch (upper[0]) {
        case 'C': pc = 0; break;
        case 'D': pc = 2; break;
        case 'E': pc = 4; break;
        case 'F': pc = 5; break;
        case 'G': pc = 7; break;
        case 'A': pc = 9; break;
        case 'B': pc = 11; break;
        default: return fallback;
    }
    int pos = 1;
    if (pos < upper.length()) {
        if (upper[pos] == '#') { pc += 1; ++pos; }
        else if (upper[pos] == 'B') { pc -= 1; ++pos; }
    }
    const int oct = upper.substring (pos).getIntValue();
    return std::clamp ((oct + 2) * 12 + pc, 0, 127);
}

float parseVolumeLinear (const juce::String& text, float fallbackLinear) noexcept
{
    const auto t = text.trim().toLowerCase();
    if (t.isEmpty())
        return fallbackLinear;
    if (t.endsWith ("db")) {
        const float db = std::clamp (t.dropLastCharacters (2).trim().getFloatValue(), -60.0f, 12.0f);
        return std::pow (10.0f, db / 20.0f);
    }
    const float lin = t.getFloatValue();
    return std::clamp (lin > 0.0f ? lin : fallbackLinear, 0.0f, 4.0f);
}

bool parseBoolAttr (const juce::String& text, bool fallback) noexcept
{
    const auto t = text.trim().toLowerCase();
    if (t == "true" || t == "1" || t == "yes") return true;
    if (t == "false" || t == "0" || t == "no") return false;
    return fallback;
}

float parseFloatAttr (const juce::XmlElement& el, const char* attr, float fallback) noexcept
{
    if (! el.hasAttribute (attr))
        return fallback;
    return el.getStringAttribute (attr).trim().getFloatValue();
}

juce::File resolveRelativeSample (const juce::File& baseDir, const juce::String& rawPath)
{
    const auto normalized = rawPath.replaceCharacter ('\\', '/').trim();
    if (normalized.isEmpty())
        return {};
    auto direct = baseDir.getChildFile (normalized);
    if (direct.existsAsFile())
        return direct;

    // Case-insensitive segment fallback (many Windows-authored Pianobook presets have case mismatches!)
    auto cur = baseDir;
    const auto parts = juce::StringArray::fromTokens (normalized, "/", "");
    for (int i = 0; i < parts.size(); ++i) {
        const auto seg = parts[i];
        if (seg.isEmpty() || seg == ".") continue;
        if (seg == "..") { cur = cur.getParentDirectory(); continue; }
        auto next = cur.getChildFile (seg);
        if (next.exists()) {
            cur = next;
            continue;
        }
        bool matched = false;
        for (const auto& child : cur.findChildFiles (juce::File::findFilesAndDirectories, false)) {
            if (child.getFileName().equalsIgnoreCase (seg)) {
                cur = child;
                matched = true;
                break;
            }
        }
        if (! matched)
            return {};
    }
    return cur.existsAsFile() ? cur : juce::File();
}

bool isCancelled (const std::atomic<bool>* cancelFlag) noexcept
{
    return cancelFlag != nullptr && cancelFlag->load (std::memory_order_relaxed);
}

std::shared_ptr<const SharedAudioBuffer> decodeFromReader (juce::AudioFormatReader* reader,
                                                           const std::atomic<bool>* cancelFlag)
{
    if (reader == nullptr || reader->lengthInSamples < 32 || isCancelled (cancelFlag))
        return {};

    // Cap single file decode at ~25M stereo frames (~200 MB) to stay memory-safe on monolithic pianos
    const int frames = static_cast<int> (std::min<int64_t> (reader->lengthInSamples, 25'000'000LL));
    const int ch = std::clamp (static_cast<int> (reader->numChannels), 1, 2);

    auto out = std::make_shared<SharedAudioBuffer>();
    out->sampleRate = std::clamp (reader->sampleRate, 8000.0, 192000.0);
    out->left.resize (static_cast<size_t> (frames));
    out->right.resize (static_cast<size_t> (frames));

    constexpr int chunk = 16384;
    juce::AudioBuffer<float> tmp (ch, chunk);
    for (int pos = 0; pos < frames; pos += chunk) {
        if (isCancelled (cancelFlag))
            return {};
        const int n = std::min (chunk, frames - pos);
        reader->read (&tmp, 0, n, pos, true, ch == 2);
        const float* l = tmp.getReadPointer (0);
        const float* r = tmp.getReadPointer (ch - 1);
        for (int i = 0; i < n; ++i) {
            out->left[static_cast<size_t> (pos + i)] = l[i];
            out->right[static_cast<size_t> (pos + i)] = r[i];
        }
    }
    return isCancelled (cancelFlag) ? std::shared_ptr<const SharedAudioBuffer>{} : out;
}

std::shared_ptr<const SharedAudioBuffer> decodeFile (juce::AudioFormatManager& fm,
                                                     const juce::File& f,
                                                     const std::atomic<bool>* cancelFlag)
{
    if (! f.existsAsFile() || isCancelled (cancelFlag))
        return {};
    std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (f));
    return decodeFromReader (reader.get(), cancelFlag);
}

std::shared_ptr<const SharedAudioBuffer> decodeZipEntry (juce::AudioFormatManager& fm,
                                                         juce::ZipFile& zip,
                                                         const juce::String& relPath,
                                                         const std::atomic<bool>* cancelFlag)
{
    if (isCancelled (cancelFlag))
        return {};
    const auto normTarget = relPath.replaceCharacter ('\\', '/').trim();
    int foundIdx = -1;
    for (int i = 0; i < zip.getNumEntries(); ++i) {
        if (isCancelled (cancelFlag))
            return {};
        const auto* entry = zip.getEntry (i);
        if (entry == nullptr) continue;
        const auto fn = entry->filename.replaceCharacter ('\\', '/');
        if (fn.equalsIgnoreCase (normTarget) || fn.endsWithIgnoreCase ("/" + normTarget)) {
            foundIdx = i;
            break;
        }
    }
    if (foundIdx < 0 || isCancelled (cancelFlag))
        return {};

    std::unique_ptr<juce::InputStream> stream (zip.createStreamForEntry (foundIdx));
    if (! stream)
        return {};
    juce::MemoryBlock mb;
    stream->readIntoMemoryBlock (mb);
    if (isCancelled (cancelFlag))
        return {};
    auto memStream = std::make_unique<juce::MemoryInputStream> (mb, false);
    std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (std::move (memStream)));
    return decodeFromReader (reader.get(), cancelFlag);
}

} // namespace

//==============================================================================
float SharedAudioBuffer::read (double pos, int ch) const noexcept
{
    const int n = numFrames();
    if (n < 4) return 0.0f;
    const auto& vec = (ch == 0) ? left : right;
    const double clamped = std::clamp (pos, 1.0, static_cast<double> (n - 3));
    const int i0 = static_cast<int> (clamped);
    const float f = static_cast<float> (clamped - static_cast<double> (i0));
    const float xm1 = vec[static_cast<size_t> (i0 - 1)];
    const float x0  = vec[static_cast<size_t> (i0)];
    const float x1  = vec[static_cast<size_t> (i0 + 1)];
    const float x2  = vec[static_cast<size_t> (i0 + 2)];
    const float c1 = 0.5f * (x1 - xm1);
    const float c2 = xm1 - 2.5f * x0 + 2.0f * x1 - 0.5f * x2;
    const float c3 = 0.5f * (x2 - xm1) + 1.5f * (x0 - x1);
    return ((c3 * f + c2) * f + c1) * f + x0;
}

//==============================================================================
void InstrumentSlotExchange::publish (std::shared_ptr<const LoadedPianobookInstrument> next)
{
    std::lock_guard lock (mutex);
    if (held)
        retired.push_back (std::move (held));
    held = std::move (next);
    activePtr.store (held.get(), std::memory_order_release);
    if (retired.size() > 6)
        retired.erase (retired.begin());
}

//==============================================================================
juce::File defaultPianobookFolder()
{
    const juce::File primary ("/Volumes/T7/Sound Libraries/Piano Book");
    if (primary.isDirectory())
        return primary;
    const juce::File fallback = juce::File::getSpecialLocation (juce::File::userMusicDirectory).getChildFile ("Pianobook");
    return fallback;
}

std::vector<PianobookEntry> scanPianobookFolder (const juce::File& rootFolder,
                                                 const std::atomic<bool>* cancelFlag)
{
    std::vector<PianobookEntry> out;
    if (! rootFolder.isDirectory() || isCancelled (cancelFlag))
        return out;

    for (const auto& entry : juce::RangedDirectoryIterator (rootFolder, true, "*", juce::File::findFiles)) {
        if (isCancelled (cancelFlag))
            return {};
        const auto f = entry.getFile();
        if (! (f.hasFileExtension (".dspreset") || f.hasFileExtension (".dslibrary")))
            continue;
        // Ignore macOS AppleDouble ._ resource fork files
        if (f.getFileName().startsWith ("._") || f.getFullPathName().contains ("__MACOSX"))
            continue;
        PianobookEntry e;
        e.filePath = f.getFullPathName();
        e.folderName = f.getParentDirectory().getFileName();
        e.isArchive = f.hasFileExtension (".dslibrary");
        auto title = f.getFileNameWithoutExtension().replaceCharacter ('_', ' ');
        // Prefix parent folder if preset name is generic (like "Main" or "Default")
        if (title.length() < 6 && e.folderName.isNotEmpty())
            title = e.folderName + " - " + title;
        e.displayName = title;
        out.push_back (std::move (e));
    }

    if (isCancelled (cancelFlag))
        return {};

    std::sort (out.begin(), out.end(), [] (const PianobookEntry& a, const PianobookEntry& b) {
        return a.displayName.compareIgnoreCase (b.displayName) < 0;
    });
    return out;
}

//==============================================================================
std::shared_ptr<const LoadedPianobookInstrument> loadPianobookInstrument (const juce::File& presetOrArchive,
                                                                          const std::atomic<bool>* cancelFlag)
{
    if (! presetOrArchive.existsAsFile() || isCancelled (cancelFlag))
        return {};

    juce::AudioFormatManager fm;
    fm.registerBasicFormats();

    std::unique_ptr<juce::ZipFile> archive;
    juce::String xmlText;
    juce::File baseDir = presetOrArchive.getParentDirectory();
    juce::String presetName = presetOrArchive.getFileNameWithoutExtension().replaceCharacter ('_', ' ');

    if (presetOrArchive.hasFileExtension (".dslibrary") || presetOrArchive.hasFileExtension (".zip")) {
        archive = std::make_unique<juce::ZipFile> (presetOrArchive);
        int dsIdx = -1;
        for (int i = 0; i < archive->getNumEntries(); ++i) {
            const auto* ent = archive->getEntry (i);
            if (ent == nullptr) continue;
            if (ent->filename.endsWithIgnoreCase (".dspreset") && ! ent->filename.contains ("__MACOSX")) {
                dsIdx = i;
                presetName = juce::File::createFileWithoutCheckingPath (ent->filename).getFileNameWithoutExtension();
                break;
            }
        }
        if (dsIdx < 0)
            return {};
        std::unique_ptr<juce::InputStream> s (archive->createStreamForEntry (dsIdx));
        if (! s) return {};
        xmlText = s->readEntireStreamAsString();
    } else {
        xmlText = presetOrArchive.loadFileAsString();
    }

    auto xml = juce::XmlDocument::parse (xmlText);
    if (! xml)
        return {};

    auto inst = std::make_shared<LoadedPianobookInstrument>();
    inst->name = presetName;
    inst->sourcePath = presetOrArchive.getFullPathName();

    // 1. Inspect <ui> default knob bindings for ENV_ATTACK / ENV_RELEASE / FX_FILTER_FREQUENCY
    if (auto* ui = xml->getChildByName ("ui")) {
        for (auto* tab = ui->getFirstChildElement(); tab != nullptr; tab = tab->getNextElement()) {
            for (auto* ctrl = tab->getFirstChildElement(); ctrl != nullptr; ctrl = ctrl->getNextElement()) {
                const float val = parseFloatAttr (*ctrl, "value", -1.0f);
                if (val < 0.0f) continue;
                for (auto* bind = ctrl->getFirstChildElement(); bind != nullptr; bind = bind->getNextElement()) {
                    if (! bind->hasTagName ("binding")) continue;
                    const auto param = bind->getStringAttribute ("parameter");
                    if (param == "ENV_ATTACK")
                        inst->defaultAttackSec = std::clamp (val, 0.002f, 8.0f);
                    else if (param == "ENV_RELEASE")
                        inst->defaultReleaseSec = std::clamp (val, 0.05f, 12.0f);
                    else if (param == "FX_FILTER_FREQUENCY" && val >= 80.0f)
                        inst->defaultCutoffHz = std::clamp (val, 120.0f, 20000.0f);
                }
            }
        }
    }

    // 2. Parse <groups> -> <group> -> <sample> with full inheritance & file deduplication
    auto* groupsEl = xml->getChildByName ("groups");
    if (groupsEl == nullptr)
        return {};

    const float gAttack  = parseFloatAttr (*groupsEl, "attack",  inst->defaultAttackSec);
    const float gDecay   = parseFloatAttr (*groupsEl, "decay",   3.0f);
    const float gSustain = parseFloatAttr (*groupsEl, "sustain", 0.90f);
    const float gRelease = parseFloatAttr (*groupsEl, "release", inst->defaultReleaseSec);
    const float gVol     = parseVolumeLinear (groupsEl->getStringAttribute ("volume"), 1.0f);
    const float gTuning  = parseFloatAttr (*groupsEl, "tuning", 0.0f);

    std::unordered_map<std::string, std::shared_ptr<const SharedAudioBuffer>> fileCache;

    for (auto* groupEl = groupsEl->getChildByName ("group");
         groupEl != nullptr;
         groupEl = groupEl->getNextElementWithTagName ("group"))
    {
        if (isCancelled (cancelFlag))
            return {};
        const bool grpRelease = groupEl->getStringAttribute ("trigger").equalsIgnoreCase ("release");
        if (grpRelease)
            continue; // skip mechanical key-release noise groups for clean ambient playback

        const float grpAtk  = parseFloatAttr (*groupEl, "attack",  gAttack);
        const float grpDec  = parseFloatAttr (*groupEl, "decay",   gDecay);
        const float grpSus  = parseFloatAttr (*groupEl, "sustain", gSustain);
        const float grpRel  = parseFloatAttr (*groupEl, "release", gRelease);
        const float grpVol  = gVol * parseVolumeLinear (groupEl->getStringAttribute ("volume"), 1.0f);
        const float grpTune = gTuning + parseFloatAttr (*groupEl, "tuning", 0.0f);
        const int grpLoVel  = std::clamp (groupEl->getIntAttribute ("loVel", 0), 0, 127);
        const int grpHiVel  = std::clamp (groupEl->getIntAttribute ("hiVel", 127), 0, 127);
        const int grpLoCC64 = std::clamp (groupEl->getIntAttribute ("loCC64", 0), 0, 127);
        const int grpHiCC64 = std::clamp (groupEl->getIntAttribute ("hiCC64", 127), 0, 127);
        const int grpSeqLen = std::max (1, groupEl->getIntAttribute ("seqLength", 1));
        const bool grpLoop  = parseBoolAttr (groupEl->getStringAttribute ("loopEnabled"), false);

        for (auto* sampleEl = groupEl->getChildByName ("sample");
             sampleEl != nullptr;
             sampleEl = sampleEl->getNextElementWithTagName ("sample"))
        {
            if (isCancelled (cancelFlag))
                return {};
            if (sampleEl->getStringAttribute ("trigger").equalsIgnoreCase ("release"))
                continue;

            const auto relPath = sampleEl->getStringAttribute ("path").trim();
            if (relPath.isEmpty())
                continue;

            const std::string key = relPath.toLowerCase().toStdString();
            std::shared_ptr<const SharedAudioBuffer> buf;
            if (auto it = fileCache.find (key); it != fileCache.end()) {
                buf = it->second;
            } else {
                if (archive) {
                    buf = decodeZipEntry (fm, *archive, relPath, cancelFlag);
                } else {
                    const auto resolved = resolveRelativeSample (baseDir, relPath);
                    buf = decodeFile (fm, resolved, cancelFlag);
                }
                if (isCancelled (cancelFlag))
                    return {};
                fileCache.emplace (key, buf);
            }

            if (! buf || ! buf->valid())
                continue;

            SampleZone z;
            z.buffer = buf;
            z.rootNote = parseNoteNumber (sampleEl->getStringAttribute ("rootNote"), 60);
            z.loNote   = parseNoteNumber (sampleEl->getStringAttribute ("loNote"), z.rootNote);
            z.hiNote   = parseNoteNumber (sampleEl->getStringAttribute ("hiNote"), z.rootNote);
            if (z.loNote > z.hiNote) std::swap (z.loNote, z.hiNote);

            z.loVel  = std::clamp (sampleEl->getIntAttribute ("loVel", grpLoVel), 0, 127);
            z.hiVel  = std::clamp (sampleEl->getIntAttribute ("hiVel", grpHiVel), 0, 127);
            z.loCC64 = grpLoCC64;
            z.hiCC64 = grpHiCC64;
            z.seqPosition = sampleEl->getIntAttribute ("seqPosition", 0);
            z.seqLength   = std::max (grpSeqLen, sampleEl->getIntAttribute ("seqLength", grpSeqLen));

            const double maxFrames = static_cast<double> (buf->numFrames() - 3);
            z.startFrame = std::clamp (sampleEl->getDoubleAttribute ("start", 0.0), 0.0, std::max (0.0, maxFrames - 32.0));
            const double rawEnd = sampleEl->getDoubleAttribute ("end", maxFrames);
            z.endFrame = std::clamp (rawEnd > z.startFrame + 32.0 ? rawEnd : maxFrames, z.startFrame + 32.0, maxFrames);

            z.loopEnabled = parseBoolAttr (sampleEl->getStringAttribute ("loopEnabled"), grpLoop);
            z.loopStart = std::clamp (sampleEl->getDoubleAttribute ("loopStart", z.startFrame), z.startFrame, z.endFrame - 16.0);
            const double rawLoopEnd = sampleEl->getDoubleAttribute ("loopEnd", z.endFrame);
            z.loopEnd = std::clamp (rawLoopEnd > z.loopStart + 16.0 ? rawLoopEnd : z.endFrame, z.loopStart + 16.0, z.endFrame);
            z.loopCrossfade = std::clamp (sampleEl->getDoubleAttribute ("loopCrossfade", 2048.0), 64.0,
                                          std::max (64.0, (z.loopEnd - z.loopStart) * 0.25));

            z.gain = std::clamp (grpVol * parseVolumeLinear (sampleEl->getStringAttribute ("volume"), 1.0f), 0.05f, 3.0f);
            const float pan = std::clamp (parseFloatAttr (*sampleEl, "pan", 0.0f) / 100.0f, -1.0f, 1.0f);
            const float panAngle = (0.5f + 0.5f * pan) * (0.5f * kPi);
            z.panL = std::cos (panAngle);
            z.panR = std::sin (panAngle);
            z.tuningSemis = grpTune + parseFloatAttr (*sampleEl, "tuning", 0.0f);

            z.attackSec  = std::clamp (parseFloatAttr (*sampleEl, "attack",  grpAtk), 0.002f, 10.0f);
            z.decaySec   = std::clamp (parseFloatAttr (*sampleEl, "decay",   grpDec), 0.05f, 30.0f);
            z.sustainLvl = std::clamp (parseFloatAttr (*sampleEl, "sustain", grpSus), 0.0f, 1.0f);
            z.releaseSec = std::clamp (parseFloatAttr (*sampleEl, "release", grpRel), 0.04f, 15.0f);

            inst->zones.push_back (std::move (z));
        }
    }

    if (! inst->valid())
        return {};

    // Infer round-robin cycle length per note when seqPosition is used without explicit seqLength
    for (auto& z : inst->zones) {
        if (z.seqPosition > 0) {
            int maxSeq = z.seqPosition;
            for (const auto& other : inst->zones) {
                if (other.loNote <= z.rootNote && other.hiNote >= z.rootNote
                    && other.loVel <= z.hiVel && other.hiVel >= z.loVel)
                    maxSeq = std::max (maxSeq, other.seqPosition);
            }
            z.seqLength = std::max (z.seqLength, maxSeq);
        }
    }

    // Measure representative peak across loaded zones for safe consistent headroom (-14..-16 dBFS)
    float maxZonePeak = 0.0f;
    for (size_t i = 0; i < inst->zones.size(); i += std::max<size_t> (1, inst->zones.size() / 12)) {
        const auto& z = inst->zones[i];
        const int s0 = static_cast<int> (z.startFrame);
        const int s1 = std::min (z.buffer->numFrames(), static_cast<int> (z.endFrame));
        const int stride = std::max (1, (s1 - s0) / 1024);
        for (int s = s0; s < s1; s += stride) {
            const float p = std::max (std::fabs (z.buffer->left[static_cast<size_t> (s)]),
                                      std::fabs (z.buffer->right[static_cast<size_t> (s)])) * z.gain;
            maxZonePeak = std::max (maxZonePeak, p);
        }
    }
    if (maxZonePeak > 0.02f)
        inst->autoNormGain = std::clamp (0.68f / maxZonePeak, 0.20f, 3.5f);

    return inst;
}

//==============================================================================
void PianobookSamplerEngine::prepare (double sampleRate) noexcept
{
    sr = sampleRate > 1000.0 ? sampleRate : 48000.0;
    reset();
}

void PianobookSamplerEngine::reset() noexcept
{
    for (auto& v : voices)
        v.reset();
    rrCounter.fill (0);
    sustainPedal = false;
    cc1Mod = 0.55f;
    cc11Expr = 0.85f;
    cc74Bright = 0.65f;
    pitchBendSemis = 0.0f;
    smoothExpr = 0.85f;
    smoothCutNorm = 0.85f;
}

void PianobookSamplerEngine::setMacros (float tone01, float attackScale, float releaseScale) noexcept
{
    macroTone = std::clamp (tone01, 0.05f, 1.0f);
    macroAttackScale = std::clamp (attackScale, 0.25f, 4.0f);
    macroReleaseScale = std::clamp (releaseScale, 0.25f, 4.0f);
}

int PianobookSamplerEngine::activeVoiceCount() const noexcept
{
    int n = 0;
    for (const auto& v : voices)
        if (v.active) ++n;
    return n;
}

void PianobookSamplerEngine::noteOn (int note, float vel01, const LoadedPianobookInstrument* inst) noexcept
{
    if (inst == nullptr || ! inst->valid() || note < 0 || note > 127)
        return;

    const int vel7 = std::clamp (static_cast<int> (std::lround (vel01 * 127.0f)), 1, 127);
    const int cc64 = sustainPedal ? 127 : 0;
    const int rr = rrCounter[static_cast<size_t> (note)]++;

    // Find best matching zone (supports multi-group layering up to 2 simultaneous layers if groups overlap!)
    int triggered = 0;
    for (const auto& z : inst->zones) {
        if (note < z.loNote || note > z.hiNote) continue;
        if (vel7 < z.loVel || vel7 > z.hiVel) continue;
        if (cc64 < z.loCC64 || cc64 > z.hiCC64) continue;
        if (z.seqPosition > 0 && ((rr % std::max (1, z.seqLength)) + 1) != z.seqPosition) continue;

        // Pick idle or oldest/quietest voice
        int slot = -1;
        for (int i = 0; i < kMaxVoices; ++i) {
            if (! voices[static_cast<size_t> (i)].active) {
                slot = i;
                break;
            }
        }
        if (slot < 0) {
            uint64_t oldest = UINT64_MAX;
            slot = 0;
            for (int i = 0; i < kMaxVoices; ++i) {
                const auto& vv = voices[static_cast<size_t> (i)];
                const uint64_t score = vv.held ? vv.stamp + 1000000ULL : vv.stamp;
                if (score < oldest) { oldest = score; slot = i; }
            }
        }

        auto& v = voices[static_cast<size_t> (slot)];
        v.reset();
        v.active = true;
        v.held = true;
        v.sustained = false;
        v.midiNote = note;
        v.velocity = std::clamp (vel01, 0.04f, 1.0f);
        v.stamp = ++voiceClock;
        v.zone = &z;
        v.playPos = z.startFrame;

        const double semis = static_cast<double> (note - z.rootNote) + static_cast<double> (z.tuningSemis);
        v.baseStep = (z.buffer->sampleRate / sr) * std::exp2 (semis / 12.0);

        const float atk = std::clamp (z.attackSec * macroAttackScale, 0.002f, 10.0f);
        const float rel = std::clamp (z.releaseSec * macroReleaseScale, 0.04f, 16.0f);
        v.stage = Voice::EnvStage::Attack;
        v.env = 0.0f;
        v.envInc = 1.0f / std::max (16.0f, atk * static_cast<float> (sr));
        v.decayRate = std::exp (-3.0f / std::max (128.0f, z.decaySec * static_cast<float> (sr)));
        v.relInc = 1.0f / std::max (64.0f, rel * static_cast<float> (sr));

        if (++triggered >= 2)
            break;
    }

    // Fallback: if strict velocity/CC64 filter matched nothing, pick closest root note
    if (triggered == 0) {
        const SampleZone* best = nullptr;
        int bestDist = 999;
        for (const auto& z : inst->zones) {
            const int d = std::abs (note - z.rootNote);
            if (d < bestDist) { bestDist = d; best = &z; }
        }
        if (best != nullptr) {
            auto& v = voices[static_cast<size_t> (voiceClock % kMaxVoices)];
            v.reset();
            v.active = true;
            v.held = true;
            v.midiNote = note;
            v.velocity = std::clamp (vel01, 0.04f, 1.0f);
            v.stamp = ++voiceClock;
            v.zone = best;
            v.playPos = best->startFrame;
            v.baseStep = (best->buffer->sampleRate / sr)
                       * std::exp2 ((static_cast<double> (note - best->rootNote) + best->tuningSemis) / 12.0);
            v.stage = Voice::EnvStage::Attack;
            v.envInc = 1.0f / std::max (16.0f, std::clamp (best->attackSec * macroAttackScale, 0.002f, 10.0f) * static_cast<float> (sr));
            v.decayRate = std::exp (-3.0f / std::max (128.0f, best->decaySec * static_cast<float> (sr)));
            v.relInc = 1.0f / std::max (64.0f, std::clamp (best->releaseSec * macroReleaseScale, 0.04f, 16.0f) * static_cast<float> (sr));
        }
    }
}

void PianobookSamplerEngine::noteOff (int note) noexcept
{
    for (auto& v : voices) {
        if (v.active && v.midiNote == note && v.held) {
            v.held = false;
            if (sustainPedal) {
                v.sustained = true;
            } else {
                v.stage = Voice::EnvStage::Release;
                v.relStart = v.env;
                v.relPhase = 0.0f;
            }
        }
    }
}

void PianobookSamplerEngine::allNotesOff() noexcept
{
    for (auto& v : voices) {
        if (v.active) {
            v.held = false;
            v.sustained = false;
            v.stage = Voice::EnvStage::Release;
            v.relStart = v.env;
            v.relPhase = 0.0f;
            v.relInc = 1.0f / std::max (64.0f, 0.12f * static_cast<float> (sr));
        }
    }
}

void PianobookSamplerEngine::handleMessage (const juce::MidiMessage& msg, const LoadedPianobookInstrument* inst) noexcept
{
    if (msg.isNoteOn()) {
        noteOn (msg.getNoteNumber(), msg.getFloatVelocity(), inst);
    } else if (msg.isNoteOff()) {
        noteOff (msg.getNoteNumber());
    } else if (msg.isSustainPedalOn()) {
        sustainPedal = true;
    } else if (msg.isSustainPedalOff()) {
        sustainPedal = false;
        for (auto& v : voices) {
            if (v.active && v.sustained) {
                v.sustained = false;
                v.stage = Voice::EnvStage::Release;
                v.relStart = v.env;
                v.relPhase = 0.0f;
            }
        }
    } else if (msg.isController()) {
        const int cc = msg.getControllerNumber();
        const float val = static_cast<float> (msg.getControllerValue()) / 127.0f;
        if (cc == 1) cc1Mod = val;
        else if (cc == 11) cc11Expr = 0.25f + 0.75f * val;
        else if (cc == 74) cc74Bright = val;
        else if (cc == 120 || cc == 123) allNotesOff();
    } else if (msg.isPitchWheel()) {
        pitchBendSemis = (static_cast<float> (msg.getPitchWheelValue() - 8192) / 8192.0f) * 2.0f;
    }
}

void PianobookSamplerEngine::render (float* outL, float* outR, const juce::MidiBuffer& midi, int numSamples) noexcept
{
    if (outL == nullptr || outR == nullptr || numSamples <= 0)
        return;

    const LoadedPianobookInstrument* inst = exchange != nullptr ? exchange->current() : nullptr;
    if (inst != lastSeenInst) {
        // Safely silence old voice pointers before the retired shared_ptr is freed!
        for (auto& v : voices)
            v.reset();
        lastSeenInst = inst;
    }

    if (inst == nullptr || ! inst->valid())
        return;

    auto it = midi.cbegin();
    const auto end = midi.cend();
    const float srF = static_cast<float> (sr);
    const float smoothAlpha = 1.0f - std::exp (-1.0f / (0.020f * srF));

    for (int s = 0; s < numSamples; ++s) {
        while (it != end && (*it).samplePosition <= s) {
            handleMessage ((*it).getMessage(), inst);
            ++it;
        }

        const float targetCut = std::clamp (macroTone * (0.45f + 0.35f * cc74Bright + 0.20f * cc1Mod), 0.12f, 1.0f);
        smoothExpr    += smoothAlpha * (cc11Expr - smoothExpr);
        smoothCutNorm += smoothAlpha * (targetCut - smoothCutNorm);

        const float cutHz = 240.0f * std::pow (19500.0f / 240.0f, smoothCutNorm);
        const float g = std::tan (kPi * std::min (cutHz, srF * 0.44f) / srF);
        constexpr float k = 1.45f; // smooth musical Butterworth-like damping
        const float a1 = 1.0f / (1.0f + g * (g + k));
        const float a2 = g * a1;
        const float a3 = g * a2;

        const double bendMul = std::exp2 (static_cast<double> (pitchBendSemis) / 12.0);

        float sumL = 0.0f, sumR = 0.0f;
        for (auto& v : voices) {
            if (! v.active || v.zone == nullptr || v.zone->buffer == nullptr)
                continue;
            const auto& z = *v.zone;

            // Advance smooth S-curve ADSR
            switch (v.stage) {
                case Voice::EnvStage::Attack:
                    v.env += v.envInc;
                    if (v.env >= 1.0f) { v.env = 1.0f; v.stage = Voice::EnvStage::Decay; }
                    break;
                case Voice::EnvStage::Decay:
                    v.env = z.sustainLvl + (v.env - z.sustainLvl) * v.decayRate;
                    if (std::fabs (v.env - z.sustainLvl) < 0.001f) {
                        v.env = z.sustainLvl;
                        v.stage = Voice::EnvStage::Sustain;
                    }
                    break;
                case Voice::EnvStage::Sustain:
                    v.env = z.sustainLvl;
                    break;
                case Voice::EnvStage::Release:
                    v.relPhase += v.relInc;
                    if (v.relPhase >= 1.0f) {
                        v.active = false;
                        continue;
                    }
                    v.env = v.relStart * std::pow (1.0f - v.relPhase, 2.3f);
                    break;
                case Voice::EnvStage::Idle:
                    v.active = false;
                    continue;
            }

            // Sample playback with crossfaded seamless looping
            float sL = z.buffer->read (v.playPos, 0);
            float sR = z.buffer->read (v.playPos, 1);

            if (z.loopEnabled && z.loopEnd > z.loopStart + 64.0) {
                const double xfade = z.loopCrossfade;
                if (v.playPos > z.loopEnd - xfade) {
                    const float t = std::clamp (static_cast<float> ((v.playPos - (z.loopEnd - xfade)) / xfade), 0.0f, 1.0f);
                    const double wrapPos = z.loopStart + (v.playPos - (z.loopEnd - xfade));
                    sL = sL * (1.0f - t) + z.buffer->read (wrapPos, 0) * t;
                    sR = sR * (1.0f - t) + z.buffer->read (wrapPos, 1) * t;
                }
            }

            v.playPos += v.baseStep * bendMul;
            if (z.loopEnabled && z.loopEnd > z.loopStart + 64.0) {
                if (v.playPos >= z.loopEnd)
                    v.playPos = z.loopStart + std::fmod (v.playPos - z.loopStart, z.loopEnd - z.loopStart);
            } else if (v.playPos >= z.endFrame) {
                v.active = false;
                continue;
            }

            // Per-voice ZDF 12dB low-pass tone sculpting
            const float v3L = sL - v.ic2L;
            const float v1L = a1 * v.ic1L + a2 * v3L;
            const float v2L = v.ic2L + a2 * v.ic1L + a3 * v3L;
            v.ic1L = 2.0f * v1L - v.ic1L;
            v.ic2L = 2.0f * v2L - v.ic2L;
            if (std::fabs (v.ic1L) < 1.0e-20f) v.ic1L = 0.0f;
            if (std::fabs (v.ic2L) < 1.0e-20f) v.ic2L = 0.0f;

            const float v3R = sR - v.ic2R;
            const float v1R = a1 * v.ic1R + a2 * v3R;
            const float v2R = v.ic2R + a2 * v.ic1R + a3 * v3R;
            v.ic1R = 2.0f * v1R - v.ic1R;
            v.ic2R = 2.0f * v2R - v.ic2R;
            if (std::fabs (v.ic1R) < 1.0e-20f) v.ic1R = 0.0f;
            if (std::fabs (v.ic2R) < 1.0e-20f) v.ic2R = 0.0f;

            const float velCurve = 0.32f + 0.68f * (v.velocity * v.velocity);
            const float gain = v.env * velCurve * z.gain * inst->autoNormGain * smoothExpr * 0.68f;
            sumL += v2L * gain * z.panL;
            sumR += v2R * gain * z.panR;
        }

        outL[s] += sumL;
        outR[s] += sumR;
    }

    while (it != end) {
        handleMessage ((*it).getMessage(), inst);
        ++it;
    }
}

} // namespace aether_ambient
