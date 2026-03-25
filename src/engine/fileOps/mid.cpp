/**
 * Furnace Tracker - multi-system chiptune tracker
 * Copyright (C) 2021-2026 tildearrow and contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License along
 * with this program; if not, write to the Free Software Foundation, Inc.,
 * 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.
 */

#include "fileOpsCommon.h"
#include "../../fileutils.h"

// MIDI event types
#define MIDI_NOTE_OFF 0x80
#define MIDI_NOTE_ON 0x90
#define MIDI_POLY_AFTERTOUCH 0xa0
#define MIDI_CONTROL_CHANGE 0xb0
#define MIDI_PROGRAM_CHANGE 0xc0
#define MIDI_CHANNEL_AFTERTOUCH 0xd0
#define MIDI_PITCH_BEND 0xe0
#define MIDI_SYSEX 0xf0
#define MIDI_META 0xff

// MIDI meta event types
#define META_TRACK_NAME 0x03
#define META_END_OF_TRACK 0x2f
#define META_SET_TEMPO 0x51

#define MIDI_TRACK_MAGIC "MTrk"

struct MidiEvent {
  unsigned int tick;
  unsigned char type;
  unsigned char channel;
  unsigned char data1;
  unsigned char data2;
  unsigned int tempo;
};

static unsigned int readVarLen(SafeReader& reader) {
  unsigned int value=0;
  unsigned char c;
  do {
    c=reader.readC();
    value=(value<<7)|(c&0x7f);
  } while (c&0x80);
  return value;
}

// GM program category -> FM patch mapping (libOPNMIDI-inspired)
// Each entry: alg, fb, then for each op (0-3): tl, ar, dr, sl, rr, mult, dt
struct FMPatchDef {
  unsigned char alg, fb;
  struct {
    unsigned char tl, ar, dr, sl, rr, mult, dt;
  } op[4];
};

// basic FM patches for GM instrument families
// these are simplified approximations inspired by common OPN2 patches
static const FMPatchDef gmFamilyPatches[17]={
  // 0: Piano (GM 0-7)
  {4, 5, {{42,31,8,15,3,5,5}, {18,31,10,15,4,1,0}, {48,31,4,11,1,1,5}, {0,31,3,15,9,1,0}}},
  // 1: Chromatic Percussion (GM 8-15)
  {4, 6, {{30,31,12,10,8,3,0}, {20,31,14,12,9,1,0}, {35,31,10,8,6,2,3}, {0,31,10,10,10,1,0}}},
  // 2: Organ (GM 16-23)
  {7, 3, {{25,31,3,5,2,2,0}, {20,31,3,5,2,4,0}, {22,31,3,5,2,1,0}, {0,31,3,5,2,1,0}}},
  // 3: Guitar (GM 24-31)
  {4, 5, {{38,31,10,12,5,3,3}, {22,31,12,14,6,1,0}, {42,31,8,10,4,1,3}, {0,31,8,12,7,1,0}}},
  // 4: Bass (GM 32-39)
  {4, 4, {{35,31,6,10,4,1,0}, {28,31,8,12,5,1,0}, {45,31,5,8,3,1,0}, {0,31,5,10,6,1,0}}},
  // 5: Strings (GM 40-47)
  {2, 3, {{35,20,3,4,1,1,0}, {25,18,2,3,1,2,0}, {40,22,3,5,2,1,3}, {0,20,2,4,2,1,0}}},
  // 6: Ensemble (GM 48-55)
  {2, 4, {{32,22,3,5,2,2,0}, {22,20,2,4,1,1,3}, {38,24,3,6,2,1,0}, {0,22,2,4,2,1,0}}},
  // 7: Brass (GM 56-63)
  {4, 6, {{32,31,5,8,3,1,0}, {18,31,6,10,4,1,0}, {40,31,4,6,2,3,3}, {0,31,4,8,5,1,0}}},
  // 8: Reed (GM 64-71)
  {4, 5, {{36,31,6,10,4,2,0}, {20,31,8,12,5,1,3}, {44,31,5,8,3,1,0}, {0,31,5,10,6,1,0}}},
  // 9: Pipe (GM 72-79)
  {4, 3, {{38,31,4,6,3,1,0}, {24,31,5,8,4,2,0}, {42,31,3,5,2,1,0}, {0,31,3,6,4,1,0}}},
  // 10: Synth Lead (GM 80-87)
  {4, 6, {{30,31,4,8,3,2,3}, {16,31,5,10,4,1,0}, {36,31,3,6,2,3,3}, {0,31,3,8,5,1,0}}},
  // 11: Synth Pad (GM 88-95)
  {2, 2, {{30,16,2,3,1,1,0}, {22,14,1,2,1,2,0}, {35,18,2,4,1,1,3}, {0,16,1,3,1,1,0}}},
  // 12: Synth Effects (GM 96-103)
  {5, 5, {{28,31,8,10,6,3,5}, {20,31,10,12,7,1,0}, {34,31,6,8,5,2,3}, {0,31,6,10,8,1,0}}},
  // 13: Ethnic (GM 104-111)
  {4, 5, {{36,31,10,12,6,2,0}, {22,31,12,14,7,1,3}, {40,31,8,10,5,1,0}, {0,31,8,12,8,1,0}}},
  // 14: Percussive (GM 112-119)
  {4, 7, {{25,31,14,10,10,3,0}, {18,31,15,12,12,1,0}, {30,31,12,8,8,2,3}, {0,31,12,10,10,1,0}}},
  // 15: Sound Effects (GM 120-127)
  {5, 4, {{20,31,10,8,8,4,5}, {15,31,12,10,10,1,0}, {25,31,8,6,6,3,3}, {0,31,8,8,10,1,0}}},
  // 16: Drums (channel 10)
  {4, 7, {{20,31,15,8,12,1,0}, {15,31,15,10,14,1,0}, {25,31,14,6,10,3,0}, {0,31,14,8,12,1,0}}},
};

static void applyFMPatch(DivInstrument* ins, const FMPatchDef& patch) {
  ins->type=DIV_INS_FM;
  ins->fm.alg=patch.alg;
  ins->fm.fb=patch.fb;
  for (int i=0; i<4; i++) {
    ins->fm.op[i].tl=patch.op[i].tl;
    ins->fm.op[i].ar=patch.op[i].ar;
    ins->fm.op[i].dr=patch.op[i].dr;
    ins->fm.op[i].sl=patch.op[i].sl;
    ins->fm.op[i].rr=patch.op[i].rr;
    ins->fm.op[i].mult=patch.op[i].mult;
    ins->fm.op[i].dt=patch.op[i].dt;
  }
}

// GM program names for the 16 families
static const char* gmFamilyNames[17]={
  "Piano", "Chromatic Perc", "Organ", "Guitar",
  "Bass", "Strings", "Ensemble", "Brass",
  "Reed", "Pipe", "Synth Lead", "Synth Pad",
  "Synth FX", "Ethnic", "Percussive", "Sound FX",
  "Drums"
};

// GM family -> OPN instrument subdirectory
static const char* gmFamilyOPNDir[17]={
  "keys", "percussion", "keys", "guitar",
  "bass", "strings", "strings", "horn",
  "wind", "wind", "synth", "synth",
  "effect", "percussion", "percussion", "effect",
  "drums"
};

// default .fui file to load for each GM family
static const char* gmFamilyOPNDefault[17]={
  "Piano.fui", "Marimba.fui", "Organ 3.fui", "ElectricGuitar.fui",
  "Bass.fui", "String.fui", "Slow Strings.fui", "Trumpet 1.fui",
  "Clarinet.fui", "BottleBlow.fui", "Metallic FM Lead.fui", "Kirby SNES Synth Pad.fui",
  "weird.fui", "Kalimba.fui", "BellMD.fui", "Wind.fui",
  "Drum.fui"
};

// try to find the OPN instruments directory
static String findOPNInsDir() {
#ifdef FURNACE_DATADIR
  String ddPath=FURNACE_DATADIR;
  ddPath+=DIR_SEPARATOR_STR;
  ddPath+="instruments";
  ddPath+=DIR_SEPARATOR_STR;
  ddPath+="OPN";
  if (dirExists(ddPath.c_str())) return ddPath;
#endif
  // try relative paths for dev builds
  if (dirExists("instruments" DIR_SEPARATOR_STR "OPN")) {
    return "instruments" DIR_SEPARATOR_STR "OPN";
  }
  return "";
}

bool DivEngine::loadMidi(unsigned char* file, size_t len) {
  struct InvalidHeaderException {};
  bool success=false;
  SafeReader reader=SafeReader(file,len);
  warnings="";

  try {
    DivSong ds;
    ds.version=DIV_VERSION_MID;
    ds.tuning=440.0f;

    // read MIDI header
    char magic[4];
    if (reader.read(magic,4)!=4) {
      logE("not a MIDI file");
      throw InvalidHeaderException();
    }
    if (memcmp(magic,DIV_MIDI_MAGIC,4)!=0) {
      logE("not a MIDI file");
      throw InvalidHeaderException();
    }

    unsigned int headerLen=reader.readI_BE();
    if (headerLen<6) {
      logE("MIDI header too short");
      throw InvalidHeaderException();
    }
    unsigned short format=reader.readS_BE();
    unsigned short trackCount=reader.readS_BE();
    short division=reader.readS_BE();

    if (headerLen>6) {
      reader.seek(headerLen-6,SEEK_CUR);
    }

    logD("MIDI format %d, %d tracks, division %d",format,trackCount,division);

    if (format>2) {
      logE("unsupported MIDI format %d",format);
      lastError="unsupported MIDI format";
      delete[] file;
      return false;
    }

    // parse all tracks and collect events with absolute tick times
    std::vector<MidiEvent> allEvents;
    String songName;
    String trackNames[256]; // per-track names
    // which MIDI channels appear in each track (for name mapping)
    bool trackChannels[256][16];
    memset(trackChannels,0,sizeof(trackChannels));

    for (unsigned short t=0; t<trackCount; t++) {
      // read track header - EOF here means truly incomplete file
      char trkMagic[4];
      if (reader.read(trkMagic,4)!=4) {
        if (t==0) {
          logE("premature end of file reading track %d",t);
          throw EndOfFileException(&reader,reader.tell());
        }
        logW("premature end of file reading track %d header, skipping remaining tracks",t);
        break;
      }
      if (memcmp(trkMagic,MIDI_TRACK_MAGIC,4)!=0) {
        logE("invalid track magic for track %d",t);
        throw InvalidHeaderException();
      }
      unsigned int trackLen=reader.readI_BE();
      size_t trackStart=reader.tell();
      size_t trackEnd=trackStart+trackLen;

      unsigned int absTick=0;
      unsigned char runningStatus=0;

      // parse track events - handle EOF gracefully per-track
      try {
        while (reader.tell()<trackEnd && !reader.isEOF()) {
          unsigned int delta=readVarLen(reader);
          absTick+=delta;

          unsigned char statusByte=reader.readC();

          // handle running status
          if (statusByte<0x80) {
            if (runningStatus==0) {
              logW("data byte without running status at track %d",t);
              continue;
            }
            statusByte=runningStatus;
            reader.seek(-1,SEEK_CUR);
          }

          if (statusByte>=0x80 && statusByte<0xf0) {
            runningStatus=statusByte;
          }

          unsigned char eventType=statusByte&0xf0;
          unsigned char channel=statusByte&0x0f;

          MidiEvent ev;
          ev.tick=absTick;
          ev.type=eventType;
          ev.channel=channel;
          ev.data1=0;
          ev.data2=0;
          ev.tempo=0;

          switch (eventType) {
            case MIDI_NOTE_OFF:
              ev.data1=reader.readC();
              ev.data2=reader.readC();
              if (t<256) trackChannels[t][channel]=true;
              allEvents.push_back(ev);
              break;
            case MIDI_NOTE_ON:
              ev.data1=reader.readC();
              ev.data2=reader.readC();
              if (ev.data2==0) {
                ev.type=MIDI_NOTE_OFF;
              }
              if (t<256) trackChannels[t][channel]=true;
              allEvents.push_back(ev);
              break;
            case MIDI_POLY_AFTERTOUCH:
              reader.readC();
              reader.readC();
              break;
            case MIDI_CONTROL_CHANGE:
              ev.data1=reader.readC();
              ev.data2=reader.readC();
              allEvents.push_back(ev);
              break;
            case MIDI_PROGRAM_CHANGE: {
              ev.data1=reader.readC();
              allEvents.push_back(ev);
              break;
            }
            case MIDI_CHANNEL_AFTERTOUCH:
              reader.readC();
              break;
            case MIDI_PITCH_BEND:
              ev.data1=reader.readC();
              ev.data2=reader.readC();
              allEvents.push_back(ev);
              break;
            default:
              if (statusByte==MIDI_META) {
                runningStatus=0;
                unsigned char metaType=reader.readC();
                unsigned int metaLen=readVarLen(reader);
                size_t metaStart=reader.tell();

                switch (metaType) {
                  case META_SET_TEMPO: {
                    if (metaLen>=3) {
                      unsigned int tempo=0;
                      tempo|=((unsigned int)(unsigned char)reader.readC())<<16;
                      tempo|=((unsigned int)(unsigned char)reader.readC())<<8;
                      tempo|=(unsigned int)(unsigned char)reader.readC();
                      ev.type=MIDI_META;
                      ev.data1=META_SET_TEMPO;
                      ev.tempo=tempo;
                      allEvents.push_back(ev);
                    }
                    break;
                  }
                  case META_TRACK_NAME: {
                    if (metaLen>0) {
                      char* buf=new char[metaLen+1];
                      reader.read(buf,metaLen);
                      buf[metaLen]=0;
                      if (songName.empty()) songName=buf;
                      if (t<256) trackNames[t]=buf;
                      delete[] buf;
                    }
                    break;
                  }
                  case META_END_OF_TRACK:
                    break;
                  default:
                    break;
                }
                if (!reader.seek(metaStart+metaLen,SEEK_SET)) {
                  break;
                }
              } else if (statusByte==MIDI_SYSEX || statusByte==0xf7) {
                runningStatus=0;
                unsigned int sysLen=readVarLen(reader);
                reader.seek(sysLen,SEEK_CUR);
              } else if (statusByte>=0xf1 && statusByte<=0xfe) {
                runningStatus=0;
                switch (statusByte) {
                  case 0xf1: reader.readC(); break;
                  case 0xf2: reader.readC(); reader.readC(); break;
                  case 0xf3: reader.readC(); break;
                  default: break;
                }
              }
              break;
          }
        }
      } catch (EndOfFileException& e) {
        logW("unexpected end of file in track %d, continuing with events read so far",t);
      }

      if (reader.tell()!=trackEnd) {
        if (trackEnd<=len) {
          reader.seek(trackEnd,SEEK_SET);
        }
      }
    }

    if (allEvents.empty()) {
      logE("no MIDI events found");
      lastError="no MIDI events found";
      delete[] file;
      return false;
    }

    // sort events by tick
    std::stable_sort(allEvents.begin(),allEvents.end(),[](const MidiEvent& a, const MidiEvent& b) {
      return a.tick<b.tick;
    });

    // ticks per beat
    int ticksPerBeat=480;
    if (division>0) {
      ticksPerBeat=division;
    } else {
      int fps=-(division>>8);
      int subFrames=division&0xff;
      ticksPerBeat=fps*subFrames;
    }

    // initial tempo
    unsigned int usPerBeat=500000; // 120 BPM default

    // find which MIDI channels are used and max polyphony
    bool channelUsed[16];
    memset(channelUsed,0,sizeof(channelUsed));
    int channelMaxPoly[16];
    memset(channelMaxPoly,0,sizeof(channelMaxPoly));
    int channelCurPoly[16];
    memset(channelCurPoly,0,sizeof(channelCurPoly));

    for (size_t i=0; i<allEvents.size(); i++) {
      const MidiEvent& ev=allEvents[i];
      if (ev.type==MIDI_NOTE_ON) {
        channelUsed[ev.channel]=true;
        channelCurPoly[ev.channel]++;
        if (channelCurPoly[ev.channel]>channelMaxPoly[ev.channel]) {
          channelMaxPoly[ev.channel]=channelCurPoly[ev.channel];
        }
      } else if (ev.type==MIDI_NOTE_OFF) {
        channelUsed[ev.channel]=true;
        if (channelCurPoly[ev.channel]>0) channelCurPoly[ev.channel]--;
      } else if (ev.type==MIDI_PROGRAM_CHANGE) {
        channelUsed[ev.channel]=true;
      } else if (ev.type==MIDI_CONTROL_CHANGE || ev.type==MIDI_PITCH_BEND) {
        channelUsed[ev.channel]=true;
      }
    }

    // map MIDI channels to tracker channels
    // like libOPNMIDI: allocate tracker voices across YM2612 chips (6 FM channels each)
    int midiChToTrackerCh[16];
    int midiChTrackerCount[16];
    int totalTrackerCh=0;

    for (int i=0; i<16; i++) {
      if (channelUsed[i]) {
        midiChToTrackerCh[i]=totalTrackerCh;
        int poly=channelMaxPoly[i];
        if (poly<1) poly=1;
        if (poly>6) poly=6; // cap at 6 (one YM2612 chip worth)
        midiChTrackerCount[i]=poly;
        totalTrackerCh+=poly;
      } else {
        midiChToTrackerCh[i]=-1;
        midiChTrackerCount[i]=0;
      }
    }

    if (totalTrackerCh<1) {
      logE("no active MIDI channels");
      lastError="no active MIDI channels";
      delete[] file;
      return false;
    }

    // set up YM2612 chips: 6 FM channels per chip
    int numChips=(totalTrackerCh+5)/6;
    if (numChips>DIV_MAX_CHIPS) numChips=DIV_MAX_CHIPS;
    int maxCh=numChips*6;
    if (totalTrackerCh>maxCh) {
      // trim channels
      int running=0;
      for (int i=0; i<16; i++) {
        if (channelUsed[i]) {
          if (running>=maxCh) {
            midiChToTrackerCh[i]=-1;
            midiChTrackerCount[i]=0;
            continue;
          }
          midiChToTrackerCh[i]=running;
          int avail=maxCh-running;
          if (midiChTrackerCount[i]>avail) midiChTrackerCount[i]=avail;
          running+=midiChTrackerCount[i];
        }
      }
      totalTrackerCh=running;
      addWarning("some MIDI channels were dropped (too many voices)");
    }

    // convert MIDI ticks to tracker rows
    int rowsPerBeat=4;
    int ticksPerRow=ticksPerBeat/rowsPerBeat;
    if (ticksPerRow<1) ticksPerRow=1;

    // find last tick
    unsigned int lastTick=0;
    for (size_t i=0; i<allEvents.size(); i++) {
      if (allEvents[i].tick>lastTick) lastTick=allEvents[i].tick;
    }

    int totalRows=(int)(lastTick/ticksPerRow)+1;
    if (totalRows<1) totalRows=1;

    // pattern layout
    int patLen=64;
    if (totalRows<=DIV_MAX_ROWS) patLen=totalRows;
    int totalPatterns=(totalRows+patLen-1)/patLen;
    if (totalPatterns>DIV_MAX_PATTERNS) {
      totalPatterns=DIV_MAX_PATTERNS;
      addWarning("song was truncated (too many patterns)");
    }

    // set up the song
    ds.name=songName.empty()?"MIDI Import":songName;
    ds.systemName="Sega Genesis/Mega Drive";
    ds.subsong[0]->patLen=patLen;
    ds.subsong[0]->ordersLen=totalPatterns;
    ds.subsong[0]->hilightA=rowsPerBeat;
    ds.subsong[0]->hilightB=rowsPerBeat*4;

    // tempo
    for (size_t i=0; i<allEvents.size(); i++) {
      if (allEvents[i].type==MIDI_META && allEvents[i].data1==META_SET_TEMPO) {
        usPerBeat=allEvents[i].tempo;
        break;
      }
    }

    double bpm=60000000.0/(double)usPerBeat;
    double rowsPerSec=(bpm*rowsPerBeat)/60.0;
    int speed=6;
    ds.subsong[0]->speeds.val[0]=speed;
    ds.subsong[0]->speeds.len=1;
    ds.subsong[0]->hz=(float)(rowsPerSec*speed);

    // orders
    for (int i=0; i<totalPatterns; i++) {
      for (int ch=0; ch<totalTrackerCh; ch++) {
        ds.subsong[0]->orders.ord[ch][i]=i;
      }
    }

    // system: YM2612 chips (6 FM channels each)
    ds.systemLen=numChips;
    for (int i=0; i<numChips; i++) {
      ds.system[i]=DIV_SYSTEM_YM2612;
      ds.systemFlags[i].set("clockSel",0); // NTSC 7.67 MHz
    }

    // map track names to MIDI channels
    String channelName[16];
    for (int mc=0; mc<16; mc++) {
      if (!channelUsed[mc]) continue;
      // find the first track that uses this channel and has a name
      int maxTrk=(trackCount<256)?trackCount:256;
      for (int ti=0; ti<maxTrk; ti++) {
        if (trackChannels[ti][mc] && !trackNames[ti].empty()) {
          channelName[mc]=trackNames[ti];
          break;
        }
      }
    }

    // channel names
    for (int mc=0; mc<16; mc++) {
      if (!channelUsed[mc]) continue;
      int base=midiChToTrackerCh[mc];
      int count=midiChTrackerCount[mc];
      for (int j=0; j<count; j++) {
        int ch=base+j;
        if (ch>=totalTrackerCh) break;
        ds.subsong[0]->chanShow[ch]=true;
        ds.subsong[0]->chanShowChanOsc[ch]=true;
        if (!channelName[mc].empty()) {
          if (count>1) {
            ds.subsong[0]->chanName[ch]=fmt::sprintf("%s %d",channelName[mc],j+1);
          } else {
            ds.subsong[0]->chanName[ch]=channelName[mc];
          }
          ds.subsong[0]->chanShortName[ch]=fmt::sprintf("M%d.%d",mc+1,j+1);
        } else if (mc==9) {
          ds.subsong[0]->chanName[ch]=fmt::sprintf("Drums %d",j+1);
          ds.subsong[0]->chanShortName[ch]=fmt::sprintf("D%d",j+1);
        } else {
          ds.subsong[0]->chanName[ch]=fmt::sprintf("MIDI Ch%d-%d",mc+1,j+1);
          ds.subsong[0]->chanShortName[ch]=fmt::sprintf("M%d.%d",mc+1,j+1);
        }
      }
    }

    // create FM instruments for each GM program family used
    // plus a drums instrument
    int channelProgram[16];
    memset(channelProgram,0,sizeof(channelProgram));
    bool programSeen[128];
    memset(programSeen,0,sizeof(programSeen));

    programSeen[0]=true;
    for (size_t i=0; i<allEvents.size(); i++) {
      if (allEvents[i].type==MIDI_PROGRAM_CHANGE) {
        programSeen[allEvents[i].data1]=true;
      }
    }

    // create one FM instrument per GM family that has programs used
    bool familySeen[17];
    memset(familySeen,0,sizeof(familySeen));
    for (int i=0; i<128; i++) {
      if (programSeen[i]) {
        familySeen[i/8]=true;
      }
    }
    // always create drums family
    for (int mc=0; mc<16; mc++) {
      if (mc==9 && channelUsed[mc]) {
        familySeen[16]=true;
        break;
      }
    }

    // find track name for each GM family based on channel usage
    String familyTrackName[17];
    for (int mc=0; mc<16; mc++) {
      if (!channelUsed[mc] || channelName[mc].empty()) continue;
      if (mc==9) {
        if (familyTrackName[16].empty()) familyTrackName[16]=channelName[mc];
      }
      // associate this channel's name with whatever program family it first uses
      // (scan events for first program change on this channel)
      int prog=0;
      for (size_t ei=0; ei<allEvents.size(); ei++) {
        if (allEvents[ei].type==MIDI_PROGRAM_CHANGE && allEvents[ei].channel==mc) {
          prog=allEvents[ei].data1;
          break;
        }
      }
      int fam=prog/8;
      if (mc!=9 && familyTrackName[fam].empty()) {
        familyTrackName[fam]=channelName[mc];
      }
    }

    // try to load real OPN .fui patches from bundled instruments
    String opnInsDir=findOPNInsDir();
    bool hasOPNIns=!opnInsDir.empty();
    if (hasOPNIns) {
      logD("MIDI import: found OPN instruments at %s",opnInsDir);
    }

    int familyToIns[17];
    memset(familyToIns,0,sizeof(familyToIns));
    int insIdx=0;

    // save engine state that instrumentFromFile clobbers
    String savedWarnings=warnings;
    String savedLastError=lastError;

    for (int f=0; f<17; f++) {
      if (!familySeen[f]) continue;

      DivInstrument* loadedIns=NULL;

      if (hasOPNIns) {
        // build path: OPN/<subdir>/<default>.fui
        String insPath=opnInsDir+DIR_SEPARATOR_STR+gmFamilyOPNDir[f]+DIR_SEPARATOR_STR+gmFamilyOPNDefault[f];

        if (fileExists(insPath.c_str())==1) {
          std::vector<DivInstrument*> loaded=instrumentFromFile(insPath.c_str(),false,true);
          if (!loaded.empty()) {
            loadedIns=loaded[0];
            // free any extras (bank files can return multiple)
            for (size_t li=1; li<loaded.size(); li++) {
              delete loaded[li];
            }
            logD("MIDI import: loaded %s for GM %s",insPath,gmFamilyNames[f]);
          }
        }
      }

      if (loadedIns!=NULL) {
        // use the loaded patch, update the name
        if (!familyTrackName[f].empty()) {
          loadedIns->name=fmt::sprintf("%s (%s)",familyTrackName[f],loadedIns->name);
        }
        ds.ins.push_back(loadedIns);
      } else {
        // fall back to hardcoded patch
        DivInstrument* ins=new DivInstrument;
        applyFMPatch(ins,gmFamilyPatches[f]);
        if (!familyTrackName[f].empty()) {
          ins->name=fmt::sprintf("%s (GM %s)",familyTrackName[f],gmFamilyNames[f]);
        } else {
          ins->name=fmt::sprintf("GM %s",gmFamilyNames[f]);
        }
        ds.ins.push_back(ins);
      }
      familyToIns[f]=insIdx;
      insIdx++;
    }

    // restore engine state
    warnings=savedWarnings;
    lastError=savedLastError;

    ds.insLen=ds.ins.size();

    // map GM program number to instrument index
    int programToIns[128];
    for (int i=0; i<128; i++) {
      programToIns[i]=familyToIns[i/8];
    }
    int drumsInsIdx=familyToIns[16];

    // voice allocation state
    struct VoiceState {
      int note;
      VoiceState(): note(-1) {}
    };
    std::vector<std::vector<VoiceState>> voices(16);
    for (int mc=0; mc<16; mc++) {
      voices[mc].resize(midiChTrackerCount[mc]);
    }

    memset(channelProgram,0,sizeof(channelProgram));

    // per-channel CC state for volume scaling
    int ccVolume[16];    // CC7 (0-127)
    int ccExpression[16]; // CC11 (0-127)
    for (int mc=0; mc<16; mc++) {
      ccVolume[mc]=100;    // GM default
      ccExpression[mc]=127; // GM default
    }

    // track max effect columns used per tracker channel
    int maxEffectCol[DIV_MAX_CHANS];
    memset(maxEffectCol,0,sizeof(maxEffectCol));

    // place events into patterns
    for (size_t i=0; i<allEvents.size(); i++) {
      const MidiEvent& ev=allEvents[i];
      int row=(int)(ev.tick/ticksPerRow);
      if (row>=totalPatterns*patLen) continue;

      int patIdx=row/patLen;
      int patRow=row%patLen;

      if (patIdx>=DIV_MAX_PATTERNS) continue;

      if (ev.type==MIDI_PROGRAM_CHANGE) {
        channelProgram[ev.channel]=ev.data1;
        continue;
      }

      if (ev.type==MIDI_META) continue;

      int mc=ev.channel;
      if (midiChToTrackerCh[mc]<0) continue;
      int baseTracker=midiChToTrackerCh[mc];
      int polyCount=midiChTrackerCount[mc];

      // CC events: apply to first voice of this MIDI channel
      if (ev.type==MIDI_CONTROL_CHANGE) {
        int ccNum=ev.data1;
        int ccVal=ev.data2;
        int ch=baseTracker; // CC goes on first voice
        if (ch>=totalTrackerCh) continue;

        DivPattern* pat=ds.subsong[0]->pat[ch].getPattern(patIdx,true);

        switch (ccNum) {
          case 7: { // volume
            ccVolume[mc]=ccVal;
            // scale velocity: (CC7 * CC11) / 127
            int vol=(ccVolume[mc]*ccExpression[mc])/127;
            pat->newData[patRow][DIV_PAT_VOL]=vol;
            break;
          }
          case 11: { // expression
            ccExpression[mc]=ccVal;
            int vol=(ccVolume[mc]*ccExpression[mc])/127;
            pat->newData[patRow][DIV_PAT_VOL]=vol;
            break;
          }
          case 10: { // pan
            // MIDI pan 0-127 -> Furnace 0x80 effect 0x00-0xFF
            int furnacePan=(ccVal*255)/127;
            if (furnacePan>255) furnacePan=255;
            // find a free effect column on this row
            int fxCol=0;
            while (fxCol<DIV_MAX_EFFECTS && pat->newData[patRow][DIV_PAT_FX(fxCol)]>=0) fxCol++;
            if (fxCol<DIV_MAX_EFFECTS) {
              pat->newData[patRow][DIV_PAT_FX(fxCol)]=0x80;
              pat->newData[patRow][DIV_PAT_FXVAL(fxCol)]=furnacePan;
              if (fxCol>=maxEffectCol[ch]) maxEffectCol[ch]=fxCol+1;
            }
            break;
          }
          case 1: { // mod wheel -> vibrato
            // MIDI 0-127 -> vibrato depth 0-F, speed fixed at 4
            int depth=(ccVal*15)/127;
            int fxCol=0;
            while (fxCol<DIV_MAX_EFFECTS && pat->newData[patRow][DIV_PAT_FX(fxCol)]>=0) fxCol++;
            if (fxCol<DIV_MAX_EFFECTS) {
              pat->newData[patRow][DIV_PAT_FX(fxCol)]=0x04;
              pat->newData[patRow][DIV_PAT_FXVAL(fxCol)]=(ccVal>0)?((4<<4)|depth):0;
              if (fxCol>=maxEffectCol[ch]) maxEffectCol[ch]=fxCol+1;
            }
            break;
          }
          default:
            break;
        }
        continue;
      }

      // pitch bend: apply to all active voices on this channel
      if (ev.type==MIDI_PITCH_BEND) {
        // 14-bit value: 8192=center, range +-2 semitones by default
        int bendVal=(ev.data2<<7)|ev.data1;
        // map to Furnace fine pitch: 0x80=center
        int furnacePitch=0x80+((bendVal-8192)*0x7F)/8192;
        if (furnacePitch<0) furnacePitch=0;
        if (furnacePitch>255) furnacePitch=255;

        for (int v=0; v<polyCount; v++) {
          int ch=baseTracker+v;
          if (ch>=totalTrackerCh) break;
          DivPattern* pat=ds.subsong[0]->pat[ch].getPattern(patIdx,true);
          int fxCol=0;
          while (fxCol<DIV_MAX_EFFECTS && pat->newData[patRow][DIV_PAT_FX(fxCol)]>=0) fxCol++;
          if (fxCol<DIV_MAX_EFFECTS) {
            pat->newData[patRow][DIV_PAT_FX(fxCol)]=0xe5;
            pat->newData[patRow][DIV_PAT_FXVAL(fxCol)]=furnacePitch;
            if (fxCol>=maxEffectCol[ch]) maxEffectCol[ch]=fxCol+1;
          }
        }
        continue;
      }

      if (ev.type!=MIDI_NOTE_ON && ev.type!=MIDI_NOTE_OFF) continue;

      if (ev.type==MIDI_NOTE_ON) {
        // find a free voice
        int voiceIdx=-1;
        for (int v=0; v<polyCount; v++) {
          if (voices[mc][v].note<0) {
            voiceIdx=v;
            break;
          }
        }
        if (voiceIdx<0) {
          voiceIdx=0; // steal first voice
        }

        voices[mc][voiceIdx].note=ev.data1;

        int ch=baseTracker+voiceIdx;
        if (ch>=totalTrackerCh) continue;

        DivPattern* pat=ds.subsong[0]->pat[ch].getPattern(patIdx,true);

        // MIDI note maps directly to Furnace note value (both 0-127 range)
        int furnaceNote=ev.data1;
        if (furnaceNote>179) furnaceNote=179;

        pat->newData[patRow][DIV_PAT_NOTE]=furnaceNote;

        // instrument
        if (mc==9) {
          pat->newData[patRow][DIV_PAT_INS]=drumsInsIdx;
        } else {
          pat->newData[patRow][DIV_PAT_INS]=programToIns[channelProgram[mc]];
        }

        // velocity scaled by CC7*CC11
        int vel=ev.data2;
        int vol=(vel*ccVolume[mc]*ccExpression[mc])/(127*127);
        if (vol>127) vol=127;
        pat->newData[patRow][DIV_PAT_VOL]=vol;

      } else if (ev.type==MIDI_NOTE_OFF) {
        int voiceIdx=-1;
        for (int v=0; v<polyCount; v++) {
          if (voices[mc][v].note==ev.data1) {
            voiceIdx=v;
            break;
          }
        }
        if (voiceIdx<0) continue;

        voices[mc][voiceIdx].note=-1;

        int ch=baseTracker+voiceIdx;
        if (ch>=totalTrackerCh) continue;

        DivPattern* pat=ds.subsong[0]->pat[ch].getPattern(patIdx,true);

        if (pat->newData[patRow][DIV_PAT_NOTE]<0) {
          pat->newData[patRow][DIV_PAT_NOTE]=DIV_NOTE_OFF;
        }
      }
    }

    // set effect columns based on what was actually used
    for (int ch=0; ch<totalTrackerCh; ch++) {
      int cols=maxEffectCol[ch];
      if (cols<1) cols=1;
      if (cols>DIV_MAX_EFFECTS) cols=DIV_MAX_EFFECTS;
      ds.subsong[0]->pat[ch].effectCols=cols;
    }

    // finalize
    ds.initDefaultSystemChans();
    ds.recalcChans();
    ds.findSubSongs();

    if (active) quitDispatch();
    BUSY_BEGIN_SOFT;
    saveLock.lock();
    song.unload();
    song=ds;
    hasLoadedSomething=true;
    changeSong(0);
    saveLock.unlock();
    BUSY_END;
    if (active) {
      initDispatch();
      BUSY_BEGIN;
      renderSamples();
      reset();
      BUSY_END;
    }
    success=true;
  } catch (EndOfFileException& e) {
    lastError="incomplete MIDI file";
  } catch (InvalidHeaderException& e) {
    lastError="invalid MIDI header";
  }
  return success;
}
