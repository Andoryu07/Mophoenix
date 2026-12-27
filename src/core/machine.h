// A complete mophun device: processor, memory, system API and peripherals.
#pragma once
#include <functional>
#include <map>
#include <memory>
#include <set>

#include "audio.h"
#include "cpu.h"
#include "gfx.h"
#include "gfx3d.h"
#include "crowd.h"
#include "link.h"
#include "vmgp.h"

namespace mpx {

struct DeviceProfile {
    const char* name;
    int width, height;
    u32 model, vendor;
    bool pen = false; // its screen can be touched
};
extern const std::vector<DeviceProfile> kDevices;
// Picks a phone for a game from hints in its file name, e.g. "[T300]".
int guessDevice(const std::string& fileName, const GameInfo& info);

enum Button : u32 {
    BtnUp = 0x1,
    BtnDown = 0x2,
    BtnLeft = 0x4,
    BtnRight = 0x8,
    BtnFire = 0x10,
    BtnSelect = 0x20,
    BtnPen = 0x40, // only on phones with a pen
    BtnFire2 = 0x100,
};

struct Input {
    u32 buttons = 0;
    int penX = 0, penY = 0; // where the pen is, or was last
    std::set<u32> keys; // phone keypad: '0'..'9', '*', '#', or vendor codes
};

struct MachineConfig {
    int device = 2;
    std::string saveDir; // empty: keep saves in memory only
    std::string gameDir; // where companion files of the game may be
    std::string language = "en";
    FontSource* font = nullptr;
    std::function<u32()> clock;              // milliseconds, monotonic
    std::function<void(const std::string&)> log;
    std::function<void(int)> vibrate;        // milliseconds, 0 = stop
    // Bluetooth and infrared: waits for another phone, or looks for one.
    // Without it, games are told that the phone has neither.
    std::function<std::shared_ptr<Link>(bool accept, Link* before)> link; // see Crowd
    // Connections over the internet; games without it are told that there is none.
    std::function<std::shared_ptr<Link>(const OnlineRequest&)> online;
    // Text messages: to a number, which may be empty when the game only reads.
    // Each one starts with the mark. Without it, the phone has none.
    std::function<std::shared_ptr<Link>(const std::string& number, const std::string& mark, bool reads)> texts;
};

class Machine final : private Cpu::Host {
public:
    Machine(std::shared_ptr<const Executable> exe, MachineConfig config);
    ~Machine() override;

    enum class Stop { Frame, Slice, Ended };
    // Runs until the game shows a frame, `budget` instructions have been
    // executed, or the game ends. Throws Error if the game crashes.
    Stop run(u32 budget);

    void setInput(const Input& in) { input_ = in; }
    const Screen& screen() const { return screen_; }
    // The last frame that the game finished.
    const std::vector<Color>& frame() const { return shown_; }
    Audio& audio() { return audio_; }
    u32 frameCount() const { return frames_; }
    u64 instructions() const { return cpu_.executed; }
    const Executable& executable() const { return *exe_; }

    Bytes saveState();
    void loadState(const Bytes& data);
    void flushSaves();

    // For tests and tools
    Memory& memory() { return mem_; }
    Cpu& cpu() { return cpu_; }
    const Cpu& cpu() const { return cpu_; }
    const DeviceProfile& device() const { return kDevices[size_t(cfg_.device)]; }
    const std::set<std::string>& missingFunctions() const { return missing_; } // that were called
    std::vector<std::string> unknownFunctions() const; // all that the game may call
    std::string lastCall() const { return lastCall_ < 0 ? "none" : functionNames_[size_t(lastCall_)]; }

private:
    using Fn = void (Machine::*)();
    struct Api {
        const char* name;
        Fn fn;
    };
    static const std::vector<Api>& graphicsApi();
    static const std::vector<Api>& graphics3dApi();
    static const std::vector<Api>& systemApi();
    static const std::vector<Api>& soundApi();

    void load();
    void link();
    void systemCall(int function) override;
    void yieldTask() override;
    void endTask() override;
    void trap(u32 pc) override;
    void log(const std::string& s) { if (cfg_.log) cfg_.log(s); }
    u32 ticks();
    // A game that keeps asking is waiting; give the host time to sleep.
    void polled() { if (++polls_ >= 64) cpu_.stop(); }
    void state(Archive& ar);

    // Arguments: four registers, then the stack. Results go to R0.
    u32 arg(int i) const { return i < 4 ? cpu_.reg[Cpu::P0 + i] : mem_.r32(cpu_.reg[Cpu::SP] + u32(i - 4) * 4); }
    s16 arg16(int i) const { return s16(arg(i)); }
    void ret(u32 v) { cpu_.reg[Cpu::R0] = v; }
    std::vector<u32> text(u32 addr, bool wide) const;
    std::string cstr(u32 addr) const;

    // Heap
    u32 alloc(u32 size);
    void release(u32 addr);
    u32 heapFree() const;

    // Tasks
    struct Task {
        s32 id = 0;
        u32 regs[33] = {};
        u32 stack = 0;
        u32 mail = 0;
    };
    void saveTask();
    bool resumeNext();
    Task* findTask(s32 id);

    // Streams
    struct Stream {
        Bytes data;
        u32 pos = 0;
        std::string file; // save file name when writable
        bool writable = false, dirty = false;
        u32 mode = 0;
        bool remote = false;        // leads to another phone or a server
        std::shared_ptr<Crowd> crowd; // the same as the link when it leads to several phones
        std::shared_ptr<Link> link; // null after loading a state: the other side is gone
    };
    enum StreamMode : u32 {
        ModeRead = 0x100,
        ModeWrite = 0x200,
        ModeCreate = 0x800,
        ModeTruncate = 0x1000,
        ModeNew = 0x2000,
        ModeAccept = 0x8000,
        TypeFile = 0,
        TypeTcp = 1,
        TypeUdp = 2,
        TypeBluetooth = 3,
        TypeInfrared = 4,
        TypeText = 5,
        TypeResource = 7,
        TypeWeb = 8,
        TypeSeveral = 9, // Bluetooth, too
    };
    s32 openStream(const std::string& name, u32 mode);
    void flush(Stream& s);
    Stream* stream(s32 h);
    std::string savePath(const std::string& file) const { return cfg_.saveDir + "/" + file; }
    bool loadSave(const std::string& file, Bytes& out);
    // A call that stops the game until the other side does something
    struct Wait {
        enum What : u32 { Nothing, Open, Read, Write, ReadFrom, Answer, Headers, News } what = Nothing;
        s32 handle = 0;
        u32 address = 0, size = 0;
    };
    void openLink(u32 mode, std::shared_ptr<Link> link);
    void wait(const Wait& w);
    bool finishWait();

    // Message box
    struct Dialog {
        bool active = false, question = false, armed = false;
        std::vector<Color> under;
        std::string title, text;
    };
    void openDialog(bool wide);
    void drawDialog();
    void runDialog();

    struct Map {
        bool valid = false;
        u8 flags = 0, format = 0, width = 0, height = 0, speed = 0, frame = 0, passed = 0;
        s16 xPan = 0, yPan = 0, x = 0, y = 0;
        u32 cells = 0, tiles = 0;
    };
    u32 mapCell(u32 x, u32 y, bool attribute) const;
    void readMap(u32 header);
    void drawMap();
    struct Sprite {
        u32 addr = 0;
        s16 x = 0, y = 0;
    };
    void drawSprite(int x, int y, u32 addr, bool keyed);
    void drawSprites();
    s32 collide(int x, int y, int w, int h, u32 from, u32 to) const;
    Color color(u32 v) const { return v & 0x80000000 ? fromRgb555(v) : screen_.palette[v & 255]; }
    void drawText(bool wide);
    FontRequest font_;
    FontSource& fontSource() { return cfg_.font ? *cfg_.font : builtinFont(); }
    void format(u32 out, u32 fmt, u32 args);

    // 3D helpers
    Vec3 vec3(u32 address) const;
    void putVec3(u32 address, Vec3 v);
    void putVec4(u32 address, Vec4 v);
    Mat4 matrix(u32 address) const;
    Rgbf bgr(u32 address) const;
    u32 listLength(u32 address, s64 count, u32 size) const;
    void projectVectors(u32 size);
    void collideLine(u32 hit, u32 line, u32 poly, u32 plane);
    void drawMesh(u32 mesh, u32 indices, s64 count, u32 topology);

    // API: graphics
    void vClearScreen(); void vFlipScreen(); void vSetForeColor(); void vSetBackColor();
    void vSetPaletteEntry(); void vGetPaletteEntry(); void vSetPalette(); void vFindRGBIndex();
    void vSetTransferMode(); void vSetClipWindow(); void vFillRect(); void vDrawLine(); void vPlot(); void vGetPixel();
    void vDrawFlatPolygon(); void vCopyRect(); void vUpdateMap(); void vUpdateSprite(); void vUpdateSpriteMap();
    void vSpriteInit(); void vSpriteDispose(); void vSpriteClear(); void vSpriteSet(); void vDrawObject(); void vDrawTile();
    void vSpriteCollision(); void vSpriteBoxCollision();
    void vMapInit(); void vMapDispose(); void vMapSetXY(); void vMapGetTile(); void vMapSetTile();
    void vMapGetAttribute(); void vMapSetAttribute();
    void vSelectFont(); void vTextOut(); void vTextOutU(); void vTextExtent(); void vTextExtentU(); void vCharExtent();
    void vSetActiveFont(); void vPrint(); void vFrameTickCount(); void vMsgBox(); void vMsgBoxU();

    // API: system
    void vNewPtr(); void vDisposePtr(); void vMemFree(); void vGetTickCount(); void vGetTime(); void vGetTimeDate();
    void vGetTimeDateUTC(); void vGetRandom(); void vSetRandom(); void vGetCaps(); void vSysCtl(); void vTerminateVMGP();
    void vSetStackSize(); void vCreateTask(); void vDisposeTask(); void vTaskAlive(); void vThisTask(); void vSend();
    void vReceive(); void vReceiveAny(); void vAbs(); void vLimit(); void htons(); void htonl();
    void vStrLen(); void vStrCpy(); void vStrCat(); void vStrCmp(); void vStrLenU(); void vStrCpyU(); void vStrCatU(); void vStrCmpU(); void vStrToU();
    void vitoa(); void vutoa(); void vatoi(); void vSprintf(); void vSprintfVa(); void DbgPrintf();
    void vDecompHdr(); void vDecompress(); void vStreamOpen(); void vStreamRead(); void vStreamWrite(); void vStreamSeek();
    void vStreamClose(); void vStreamReady(); void vStreamMode(); void vStreamFrom(); void vStreamTo(); void vGetButtonData(); void vGetPointerPos(); void vTestKey(); void vScanKeys();
    void vGetVMGPInfo(); void vUID(); void returnOne(); void returnZero();
    void vMul16(); void vDiv16(); void vSinF16(); void vCosF16();

    // API: 3D
    void vMul(); void vDiv(); void vSqrt(); void vPow(); void vSin(); void vCos(); void vTan();
    void vSetMatrixMode(); void vMatrixIdentity(); void vMatrixSetCurrent(); void vMatrixGetCurrent();
    void vMatrixSetProjection(); void vMatrixSetLight(); void vMatrixMultiply(); void vMatrixMultiply3x3();
    void vMatrixInvert(); void vMatrixTranspose(); void vMatrixTranslate(); void vMatrixScale(); void vMatrixRotateX();
    void vMatrixRotateY(); void vMatrixRotateZ(); void vMatrixRotateVector(); void vMatrixPerspective();
    void vMatrixOrtho(); void vMatrixLookAt();
    void vVectorAdd(); void vVectorSub(); void vVectorMul(); void vVectorNormalize(); void vCrossProduct();
    void vDotProduct(); void vVectorArrayAdd(); void vVectorArrayDelta(); void vVectorTransformV3();
    void vVectorTransformV4(); void vVectorProjectV3(); void vVectorProjectV4();
    void vCreatePlaneFromPoly(); void vCollisionVectorPoly(); void vCollisionVectorPlane(); void vCollisionPointBox();
    void vCollisionBoxBox(); void vBoxInViewFrustum();
    void vInit3D(); void vSetViewport(); void vSetRenderState(); void vGetSupportedRenderStates(); void vSetZBuffer(); void vGetZBufferValue();
    void vSetTexture(); void vCreateTexture(); void vSetActiveTexture(); void vDeleteTexture(); void vDeleteAllTextures();
    void vGetInteger(); void vSetFogColor(); void vSetAmbientLight(); void vResetLights(); void vSetCameraPos();
    void vSetLight(); void vSetMaterial(); void vSetMaterial2(); void vLightPoint();
    void vRenderPrimitive(); void vRenderPrimitiveIndexed(); void vDrawPolygon(); void vDrawBillboard();

    // API: sound
    void vPlayResource(); void vBeep(); void vSoundInit(); void vSoundGetHandle(); void vSoundCtrl(); void vSoundCtrlEx();
    void vSoundDispose(); void vSoundDisposeHandle();
    void loadMusic(const u8* data, size_t size);
    void vMusicLoad(); void vMusicGetHandle(); void vMusicCtrl(); void vMusicCtrlEx(); void vMusicDispose(); void vMusicDisposeHandle();

    std::shared_ptr<const Executable> exe_;
    MachineConfig cfg_;
    Memory mem_;
    Cpu cpu_;
    Screen screen_;
    Renderer3D gl_;
    std::vector<Vertex3D> vertices_; // of the mesh being drawn
    std::vector<Color> shown_;
    Audio audio_;
    Input input_;

    std::vector<Fn> functions_;
    std::vector<std::string> functionNames_;
    std::set<std::string> missing_;
    int lastCall_ = -1;
    int polls_ = 0; // clock and button checks since run() started

    u32 heapStart_ = 0, heapEnd_ = 0, stackTop_ = 0;
    std::map<u32, u32> used_, free_;

    u32 constructors_ = 0;
    std::vector<Task> tasks_; // all tasks, including the running one
    std::vector<s32> ready_;  // ids waiting for their turn
    s32 current_ = 0, nextTask_ = 1;
    u32 taskStack_ = 0x4000;

    std::map<s32, Stream> streams_;
    std::map<std::string, Bytes> memorySaves_;
    s32 nextStream_ = 1;
    Wait wait_;

    bool ended_ = false, frameDone_ = false;
    u32 frames_ = 0, clockBase_ = 0;
    u64 random_ = 0x853C49E6748FEA9BULL;

    u32 fore_ = 0, back_ = 0, transfer_ = 1, printFont_ = 0;
    bool keyedRgb332_ = false;
    std::vector<Sprite> sprites_;
    Map map_;
    Dialog dialog_;
};

} // namespace mpx
