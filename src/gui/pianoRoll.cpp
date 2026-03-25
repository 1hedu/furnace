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

#include "gui.h"
#include "guiConst.h"
#include "imgui.h"
#include "imgui_internal.h"
#include <fmt/printf.h>
#include "../engine/defines.h"

// piano roll constants
static const float PR_KEY_WIDTH=48.0f;
static const float PR_NOTE_HEIGHT=12.0f;
static const float PR_COL_WIDTH=16.0f;
static const int PR_NOTE_MIN=36;  // C-0 (internal note 60 minus 24... actually let's use 36=C-(-2))
static const int PR_NOTE_MAX=108; // C-4 top range
static const int PR_VISIBLE_NOTES=PR_NOTE_MAX-PR_NOTE_MIN;

// channel colors (hue-shifted for visual distinction)
static const ImU32 chanColors[]={
  IM_COL32(0x40,0x80,0xff,0xc0), // FM1 - blue
  IM_COL32(0x40,0xa0,0xff,0xc0), // FM2 - light blue
  IM_COL32(0x40,0xc0,0xe0,0xc0), // FM3 - cyan
  IM_COL32(0x40,0xe0,0xc0,0xc0), // FM4 - teal
  IM_COL32(0x40,0xff,0x80,0xc0), // FM5 - green
  IM_COL32(0x80,0xff,0x40,0xc0), // FM6 - lime
  IM_COL32(0xff,0xc0,0x40,0xc0), // PSG1 - orange
  IM_COL32(0xff,0x80,0x40,0xc0), // PSG2 - red-orange
  IM_COL32(0xff,0x40,0x80,0xc0), // PSG3 - pink
  IM_COL32(0xc0,0x40,0xff,0xc0), // Noise - purple
  IM_COL32(0xff,0xff,0x40,0xc0), // DAC - yellow
};
static const int NUM_CHAN_COLORS=(int)(sizeof(chanColors)/sizeof(chanColors[0]));

// note block: represents a note event found by scanning pattern data
struct PianoRollNote {
  int channel;
  int startRow;   // absolute row (order*patLen + row)
  int duration;   // in rows
  int note;       // 0-179 internal
  int ins;
  int vol;
};

void FurnaceGUI::drawPianoRoll() {
  if (nextWindow==GUI_WINDOW_PIANO_ROLL) {
    pianoRollOpen=true;
    ImGui::SetNextWindowFocus();
    nextWindow=GUI_WINDOW_NOTHING;
  }
  if (!pianoRollOpen) return;

  ImGui::SetNextWindowSizeConstraints(ImVec2(400.0f*dpiScale,300.0f*dpiScale),ImVec2(canvasW,canvasH));

  if (ImGui::Begin("Piano Roll",&pianoRollOpen,globalWinFlags,_("Piano Roll"))) {
    int chans=e->getTotalChannelCount();
    DivSubSong* sub=e->curSubSong;
    int patLen=sub->patLen;
    int ordLen=sub->ordersLen;
    int totalRows=patLen*ordLen;

    // toolbar
    if (ImGui::Button(_("Zoom In"))) {
      pianoRollZoom*=1.25f;
      if (pianoRollZoom>8.0f) pianoRollZoom=8.0f;
    }
    ImGui::SameLine();
    if (ImGui::Button(_("Zoom Out"))) {
      pianoRollZoom*=0.8f;
      if (pianoRollZoom<0.25f) pianoRollZoom=0.25f;
    }
    ImGui::SameLine();
    if (ImGui::Button(_("Follow"))) {
      pianoRollFollow=!pianoRollFollow;
    }
    if (pianoRollFollow) {
      ImGui::SameLine();
      ImGui::TextColored(ImVec4(0.0f,1.0f,0.5f,1.0f),"[ON]");
    }

    // the piano roll area
    ImVec2 avail=ImGui::GetContentRegionAvail();
    float noteH=PR_NOTE_HEIGHT*dpiScale*pianoRollZoom;
    float colW=PR_COL_WIDTH*dpiScale*pianoRollZoom;
    float keyW=PR_KEY_WIDTH*dpiScale;
    float totalH=(float)PR_VISIBLE_NOTES*noteH;
    float totalW=(float)totalRows*colW;

    // child region with scrolling
    if (ImGui::BeginChild("##PianoRollCanvas",avail,false,ImGuiWindowFlags_HorizontalScrollbar)) {
      ImDrawList* dl=ImGui::GetWindowDrawList();
      ImVec2 windowPos=ImGui::GetCursorScreenPos();

      // set content size for scroll
      ImGui::Dummy(ImVec2(keyW+totalW,totalH));

      // follow playback
      if (pianoRollFollow && e->isPlaying()) {
        int curOrder=e->getOrder();
        int curRow=e->getRow();
        int absRow=curOrder*patLen+curRow;
        float targetX=keyW+(float)absRow*colW-avail.x*0.5f;
        if (targetX<0.0f) targetX=0.0f;
        ImGui::SetScrollX(targetX);
      }

      float scrollX=ImGui::GetScrollX();
      float scrollY=ImGui::GetScrollY();

      // visible range
      int firstVisCol=(int)((scrollX-keyW)/colW);
      if (firstVisCol<0) firstVisCol=0;
      int lastVisCol=(int)((scrollX-keyW+avail.x)/colW)+1;
      if (lastVisCol>totalRows) lastVisCol=totalRows;

      int firstVisNote=(int)(scrollY/noteH);
      if (firstVisNote<0) firstVisNote=0;
      int lastVisNote=(int)((scrollY+avail.y)/noteH)+1;
      if (lastVisNote>PR_VISIBLE_NOTES) lastVisNote=PR_VISIBLE_NOTES;

      // draw piano keys on left
      for (int i=firstVisNote; i<lastVisNote; i++) {
        int noteVal=PR_NOTE_MAX-1-i;
        if (noteVal<0 || noteVal>=180) continue;
        int noteInOctave=noteVal%12;
        bool isBlack=(noteInOctave==1||noteInOctave==3||noteInOctave==6||noteInOctave==8||noteInOctave==10);

        float y=windowPos.y+(float)i*noteH-scrollY;
        float x=windowPos.x;

        // key background
        ImU32 keyCol=isBlack?IM_COL32(40,40,40,255):IM_COL32(240,240,240,255);
        dl->AddRectFilled(ImVec2(x,y),ImVec2(x+keyW,y+noteH),keyCol);
        dl->AddRect(ImVec2(x,y),ImVec2(x+keyW,y+noteH),IM_COL32(100,100,100,255));

        // note label (only on C notes)
        if (noteInOctave==0 && noteVal<180) {
          ImU32 textCol=IM_COL32(0,0,0,255);
          dl->AddText(ImVec2(x+2.0f*dpiScale,y+1.0f*dpiScale),textCol,noteNames[noteVal]);
        }
      }

      // draw grid
      float gridBase=windowPos.x+keyW-scrollX;

      // horizontal lines (note boundaries)
      for (int i=firstVisNote; i<=lastVisNote; i++) {
        float y=windowPos.y+(float)i*noteH-scrollY;
        int noteVal=PR_NOTE_MAX-1-i;
        int noteInOctave=-1;
        if (noteVal>=0 && noteVal<180) noteInOctave=noteVal%12;
        ImU32 lineCol=(noteInOctave==0)?IM_COL32(100,100,100,200):IM_COL32(60,60,60,100);
        dl->AddLine(ImVec2(windowPos.x+keyW,y),ImVec2(windowPos.x+keyW+totalW,y),lineCol);
      }

      // vertical lines (row boundaries)
      for (int col=firstVisCol; col<=lastVisCol; col++) {
        float x=gridBase+(float)col*colW;
        bool isOrderBound=(col%patLen==0);
        bool isBeat=(col%4==0);
        ImU32 lineCol;
        if (isOrderBound) {
          lineCol=IM_COL32(150,150,150,200);
        } else if (isBeat) {
          lineCol=IM_COL32(80,80,80,150);
        } else {
          lineCol=IM_COL32(50,50,50,80);
        }
        dl->AddLine(ImVec2(x,windowPos.y),ImVec2(x,windowPos.y+totalH),lineCol);
      }

      // background for grid area (between keys)
      // (drawn behind notes but we draw notes on top)

      // scan pattern data and draw note blocks
      for (int ch=0; ch<chans; ch++) {
        ImU32 noteCol=chanColors[ch%NUM_CHAN_COLORS];

        // scan through visible orders
        int firstOrder=firstVisCol/patLen;
        int lastOrder=(lastVisCol-1)/patLen;
        if (lastOrder>=ordLen) lastOrder=ordLen-1;

        for (int ord=firstOrder; ord<=lastOrder; ord++) {
          int patIdx=sub->orders.ord[ch][ord];
          DivPattern* pat=sub->pat[ch].getPattern(patIdx,false);
          if (pat==NULL) continue;

          int activeNote=-1;
          int noteStartRow=-1;
          int noteIns=-1;
          int noteVol=-1;

          // scan rows in this pattern
          for (int row=0; row<patLen; row++) {
            int absRow=ord*patLen+row;
            short n=pat->newData[row][DIV_PAT_NOTE];

            if (n>=0 && n<180) {
              // new note: close previous if any
              if (activeNote>=0) {
                drawPianoRollNoteBlock(dl,gridBase,windowPos.y,scrollY,noteH,colW,
                                       activeNote,noteStartRow,absRow-noteStartRow,noteCol,noteIns);
              }
              activeNote=n;
              noteStartRow=absRow;
              noteIns=pat->newData[row][DIV_PAT_INS];
              noteVol=pat->newData[row][DIV_PAT_VOL];
            } else if (n==DIV_NOTE_OFF || n==DIV_NOTE_REL || n==DIV_MACRO_REL) {
              // note off: close active note
              if (activeNote>=0) {
                drawPianoRollNoteBlock(dl,gridBase,windowPos.y,scrollY,noteH,colW,
                                       activeNote,noteStartRow,absRow-noteStartRow,noteCol,noteIns);
                activeNote=-1;
              }
            }
          }

          // if note is still active at end of pattern, extend to end
          if (activeNote>=0) {
            int endRow=(ord+1)*patLen;
            drawPianoRollNoteBlock(dl,gridBase,windowPos.y,scrollY,noteH,colW,
                                   activeNote,noteStartRow,endRow-noteStartRow,noteCol,noteIns);
            activeNote=-1;
          }
        }
      }

      // draw playback cursor
      if (e->isPlaying()) {
        int curOrder=e->getOrder();
        int curRow=e->getRow();
        int absRow=curOrder*patLen+curRow;
        float cx=gridBase+(float)absRow*colW;
        dl->AddLine(ImVec2(cx,windowPos.y),ImVec2(cx,windowPos.y+totalH),IM_COL32(255,255,255,200),2.0f*dpiScale);
      }

      // handle mouse interaction for placing/deleting notes
      if (ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows)) {
        ImVec2 mousePos=ImGui::GetMousePos();
        float relX=mousePos.x-gridBase+scrollX;
        float relY=mousePos.y-windowPos.y+scrollY;

        int clickCol=(int)(relX/colW);
        int clickNoteIdx=(int)(relY/noteH);
        int clickNote=PR_NOTE_MAX-1-clickNoteIdx;

        if (clickCol>=0 && clickCol<totalRows && clickNote>=PR_NOTE_MIN && clickNote<PR_NOTE_MAX) {
          int clickOrder=clickCol/patLen;
          int clickRow=clickCol%patLen;

          if (clickOrder<ordLen) {
            // left click: place note
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && mousePos.x>(windowPos.x+keyW)) {
              e->synchronized([this,ch=cursor.xCoarse,clickOrder,clickRow,clickNote](){
                if (ch>=0 && ch<e->getTotalChannelCount()) {
                  int patIdx=e->curSubSong->orders.ord[ch][clickOrder];
                  DivPattern* pat=e->curSubSong->pat[ch].getPattern(patIdx,true);
                  pat->newData[clickRow][DIV_PAT_NOTE]=(short)clickNote;
                  if (pat->newData[clickRow][DIV_PAT_INS]<0) {
                    pat->newData[clickRow][DIV_PAT_INS]=curIns;
                  }
                }
              });
              MARK_MODIFIED;
            }

            // right click: delete note
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Right) && mousePos.x>(windowPos.x+keyW)) {
              // find which channel has a note at this position
              for (int ch=0; ch<chans; ch++) {
                int patIdx=sub->orders.ord[ch][clickOrder];
                DivPattern* pat=sub->pat[ch].getPattern(patIdx,false);
                if (pat==NULL) continue;
                short n=pat->newData[clickRow][DIV_PAT_NOTE];
                if (n==clickNote) {
                  e->synchronized([this,ch,clickOrder,clickRow](){
                    int patIdx=e->curSubSong->orders.ord[ch][clickOrder];
                    DivPattern* pat=e->curSubSong->pat[ch].getPattern(patIdx,true);
                    pat->newData[clickRow][DIV_PAT_NOTE]=-1;
                    pat->newData[clickRow][DIV_PAT_INS]=-1;
                    pat->newData[clickRow][DIV_PAT_VOL]=-1;
                  });
                  MARK_MODIFIED;
                  break;
                }
              }
            }

            // tooltip
            if (mousePos.x>(windowPos.x+keyW) && clickNote>=0 && clickNote<180) {
              ImGui::BeginTooltip();
              ImGui::Text("%s | Order %d Row %d",noteNames[clickNote],clickOrder,clickRow);
              ImGui::EndTooltip();
            }
          }
        }
      }
    }
    ImGui::EndChild();
  }
  if (ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows)) curWindow=GUI_WINDOW_PIANO_ROLL;
  ImGui::End();
}

void FurnaceGUI::drawPianoRollNoteBlock(ImDrawList* dl, float gridBaseX, float gridBaseY, float scrollY,
                                         float noteH, float colW,
                                         int note, int startRow, int duration, ImU32 color, int ins) {
  if (note<PR_NOTE_MIN || note>=PR_NOTE_MAX) return;
  if (duration<=0) return;

  int noteIdx=PR_NOTE_MAX-1-note;
  float x1=gridBaseX+(float)startRow*colW;
  float y1=gridBaseY+(float)noteIdx*noteH-scrollY;
  float x2=x1+(float)duration*colW;
  float y2=y1+noteH;

  // filled rect
  dl->AddRectFilled(ImVec2(x1+1,y1+1),ImVec2(x2-1,y2-1),color,2.0f);
  // border
  ImU32 borderCol=IM_COL32(255,255,255,100);
  dl->AddRect(ImVec2(x1+1,y1+1),ImVec2(x2-1,y2-1),borderCol,2.0f);

  // note name label if block is wide enough
  float blockW=x2-x1;
  if (blockW>30.0f && note>=0 && note<180) {
    dl->AddText(ImVec2(x1+3,y1+1),IM_COL32(255,255,255,220),noteNames[note]);
  }
}
