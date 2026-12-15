// BeatLockPlugin.cpp - sumber FFGL 2 untuk Resolume (Windows).
// Mendengarkan audio sistem, mencari BPM + downbeat, menampilkan beat (tepi layar, 4 kotak
// beat, pembacaan BPM) dan secara opsional mengirim tempo / resync ke Resolume lewat OSC.

// Header Windows harus masuk lebih dulu dan tanpa NOUSER / WIN32_LEAN_AND_MEAN,
// kalau tidak ocidl.h gagal dengan "identifier 'MSG'".
#ifdef WIN32_LEAN_AND_MEAN
#undef WIN32_LEAN_AND_MEAN
#endif
#ifdef NOUSER
#undef NOUSER
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>

#include <FFGLSDK.h>

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <string>

#include "BeatEngine.h"
#include "Osc.h"
#include "WasapiCapture.h"

using namespace ffglex;

namespace {

// ---- OSC ke Resolume ---------------------------------------------------------------------
// Resolume: Preferences > OSC > aktifkan "OSC Input". Port default 7000.
// Alamat di bawah mengikuti pemetaan OSC Resolume 7; periksa lewat Shortcuts > OSC bila beda.
constexpr const char* kAddrTempo  = "/composition/tempocontroller/tempo";
constexpr const char* kAddrResync = "/composition/tempocontroller/resync";
// Parameter slider di Resolume dikirim ternormalisasi 0..1 lewat OSC. Rentang tempo 20..500.
constexpr bool   kTempoNormalized = true;
constexpr double kTempoMin = 20.0, kTempoMax = 500.0;

enum Param : unsigned int {
    P_RED, P_GREEN, P_BLUE, P_EDGE,
    P_TAP, P_RESYNC, P_AUTO,
    P_HALF, P_DOUBLE,
    P_BEATS,        // beat per bar: 2..8
    P_INPUT,        // aktif = input mic/line, mati = audio sistem
    P_SEND_TEMPO,   // kirim tempo ke Resolume
    P_SEND_BAR,     // kirim resync tiap downbeat terkunci
    P_COUNT
};

const char* kVertex = R"(#version 410 core
layout( location = 0 ) in vec4 vPosition;
layout( location = 1 ) in vec2 vUV;
out vec2 uv;
void main() {
    gl_Position = vPosition;
    uv = vUV;
}
)";

const char* kFragment = R"(#version 410 core
uniform vec2  uRes;
uniform vec3  uColor;
uniform float uEdge;
uniform float uPhase;
uniform float uBeatInBar;
uniform float uBeats;
uniform float uTempoConf;
uniform float uDownConf;
uniform float uBpm;
uniform float uLocked;
in vec2 uv;
out vec4 fragColor;

const int MASK[10] = int[10]( 0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F );

float box( vec2 p, vec2 lo, vec2 hi ) {
    vec2 s = step( lo, p ) * step( p, hi );
    return s.x * s.y;
}

// p: koordinat sel, x 0..1 dan y 0..2
float segDigit( vec2 p, int m ) {
    float r = 0.0;
    if( ( m & 0x01 ) != 0 ) r += box( p, vec2( 0.15, 1.85 ), vec2( 0.85, 2.00 ) );
    if( ( m & 0x02 ) != 0 ) r += box( p, vec2( 0.85, 1.05 ), vec2( 1.00, 1.90 ) );
    if( ( m & 0x04 ) != 0 ) r += box( p, vec2( 0.85, 0.10 ), vec2( 1.00, 0.95 ) );
    if( ( m & 0x08 ) != 0 ) r += box( p, vec2( 0.15, 0.00 ), vec2( 0.85, 0.15 ) );
    if( ( m & 0x10 ) != 0 ) r += box( p, vec2( 0.00, 0.10 ), vec2( 0.15, 0.95 ) );
    if( ( m & 0x20 ) != 0 ) r += box( p, vec2( 0.00, 1.05 ), vec2( 0.15, 1.90 ) );
    if( ( m & 0x40 ) != 0 ) r += box( p, vec2( 0.15, 0.925 ), vec2( 0.85, 1.075 ) );
    return min( r, 1.0 );
}

// komposisi "over" dengan warna premultiplied
void over( inout vec3 col, inout float a, vec3 c, float ca ) {
    col = col * ( 1.0 - ca ) + c * ca;
    a   = a * ( 1.0 - ca ) + ca;
}

void main() {
    vec2  px     = uv * uRes;
    float minDim = min( uRes.x, uRes.y );
    float env    = exp( -uPhase * 5.0 );
    bool  down   = uBeatInBar < 0.5;
    float conf   = mix( 0.3, 1.0, clamp( uTempoConf * 1.5, 0.0, 1.0 ) );
    float dconf  = mix( 0.5, 1.0, clamp( uDownConf, 0.0, 1.0 ) );
    float lockK  = mix( 0.15, 1.0, uLocked );
    vec3  accent = mix( uColor, vec3( 1.0 ), 0.65 );

    vec3  col = vec3( 0.0 );
    float a   = 0.0;

    // tepi layar: berkedip tiap beat, downbeat lebih terang. Kurang yakin -> lebih redup.
    float d     = min( min( px.x, uRes.x - px.x ), min( px.y, uRes.y - px.y ) );
    float thick = max( 2.0, uEdge * 0.12 * minDim );
    float edgeM = 1.0 - smoothstep( 0.0, thick, d );
    float flash = down ? ( 0.35 + 0.65 * env * dconf ) : ( 0.10 + 0.50 * env );
    over( col, a, ( down ? accent : uColor ), edgeM * flash * conf * lockK );

    // kotak beat di bawah tengah
    float n     = max( uBeats, 1.0 );
    float bw    = minDim * 0.06;
    float gap   = bw * 0.35;
    float total = n * bw + ( n - 1.0 ) * gap;
    vec2  org   = vec2( 0.5 * ( uRes.x - total ), 0.08 * uRes.y );
    vec2  q     = px - org;
    if( q.x >= 0.0 && q.y >= 0.0 && q.y <= bw * 0.6 ) {
        float idx    = floor( q.x / ( bw + gap ) );
        float within = q.x - idx * ( bw + gap );
        if( idx < n && within <= bw ) {
            bool  on  = abs( idx - uBeatInBar ) < 0.5;
            float lit = on ? ( 0.35 + 0.65 * env ) : 0.12;
            vec3  c   = idx < 0.5 ? accent : uColor;
            over( col, a, c, clamp( lit * lockK, 0.0, 1.0 ) );
        }
    }

    // pembacaan BPM (tujuh segmen) di atas tengah
    float cw = 0.045 * minDim;
    float sp = cw * 0.35;
    float dotW = cw * 0.30;
    float totalW = 3.0 * ( cw + sp ) + dotW + sp + cw;
    float x0 = 0.5 * ( uRes.x - totalW );
    float y0 = uRes.y - 0.05 * uRes.y - 2.0 * cw;
    int   v  = int( floor( uBpm * 10.0 + 0.5 ) );
    float seg = 0.0;
    for( int i = 0; i < 3; ++i ) {
        float xd = x0 + float( i ) * ( cw + sp );
        vec2  p  = vec2( ( px.x - xd ) / cw, ( px.y - y0 ) / cw );
        if( p.x < 0.0 || p.x > 1.0 || p.y < 0.0 || p.y > 2.0 ) continue;
        int m;
        if( uLocked < 0.5 ) {
            m = 0x40;  // "---" saat belum lock
        } else {
            int dg = i == 0 ? ( v / 1000 ) % 10 : ( i == 1 ? ( v / 100 ) % 10 : ( v / 10 ) % 10 );
            if( i == 0 && dg == 0 ) continue;  // sembunyikan nol di depan
            m = MASK[dg];
        }
        seg += segDigit( p, m );
    }
    if( uLocked > 0.5 ) {
        float xdot = x0 + 3.0 * ( cw + sp );
        seg += box( px, vec2( xdot, y0 ), vec2( xdot + dotW, y0 + dotW ) );
        float xd0 = xdot + dotW + sp;
        vec2  p0  = vec2( ( px.x - xd0 ) / cw, ( px.y - y0 ) / cw );
        if( p0.x >= 0.0 && p0.x <= 1.0 && p0.y >= 0.0 && p0.y <= 2.0 )
            seg += segDigit( p0, MASK[v % 10] );
    }
    over( col, a, mix( uColor, vec3( 1.0 ), 0.3 ), clamp( seg, 0.0, 1.0 ) * 0.9 );

    fragColor = vec4( col, a );  // premultiplied
}
)";

}  // namespace

class BeatLockPlugin : public CFFGLPlugin {
public:
    BeatLockPlugin();
    ~BeatLockPlugin() override;

    FFResult InitGL( const FFGLViewportStruct* vp ) override;
    FFResult ProcessOpenGL( ProcessOpenGLStruct* pGL ) override;
    FFResult DeInitGL() override;
    FFResult SetFloatParameter( unsigned int index, float value ) override;
    float    GetFloatParameter( unsigned int index ) override;

private:
    void startCapture();
    void stopCapture();
    template <class F> void withEngine( F&& f ) {
        std::shared_ptr<pulse::BeatEngine> e;
        {
            std::lock_guard<std::mutex> lk( engMx_ );
            e = engine_;
        }
        if( e ) f( *e );
    }
    void sendOsc( const pulse::BeatState& s );
    void applyOctave();

    ffglex::FFGLShader     shader_;
    ffglex::FFGLScreenQuad quad_;

    float v_[P_COUNT];

    pulse::WasapiCapture capture_;
    std::mutex engMx_;
    std::shared_ptr<pulse::BeatEngine> engine_;

    pulse::osc::UdpSender osc_;
    bool   oscOpen_ = false;
    double lastSentBpm_ = 0.0;
    std::chrono::steady_clock::time_point lastSend_{};
    uint64_t lastDownbeatSent_ = ~uint64_t( 0 );
};

static CFFGLPluginInfo PluginInfo(
    PluginFactory<BeatLockPlugin>,
    "BLCK",                     // ID unik 4 karakter
    "BeatLock",                 // nama di Resolume
    2, 1,                       // FFGL 2.1
    1, 0,                       // versi plugin 1.0
    FF_SOURCE,
    "Deteksi BPM dan downbeat otomatis dari audio sistem",
    "BeatLock - proyek independen, tidak berafiliasi dengan Hybrid Constructs" );

BeatLockPlugin::BeatLockPlugin() {
    SetMinInputs( 0 );
    SetMaxInputs( 0 );

    for( float& x : v_ ) x = 0.f;
    v_[P_RED] = 0.10f; v_[P_GREEN] = 0.80f; v_[P_BLUE] = 1.00f;
    v_[P_EDGE] = 0.35f;
    v_[P_BEATS] = 2.0f / 6.0f;  // 4 beat per bar
    v_[P_SEND_TEMPO] = 1.0f;    // tempo Resolume mengikuti audio secara default

    SetParamInfof( P_RED, "Red", FF_TYPE_RED );
    SetParamInfof( P_GREEN, "Green", FF_TYPE_GREEN );
    SetParamInfof( P_BLUE, "Blue", FF_TYPE_BLUE );
    SetParamInfof( P_EDGE, "Edge", FF_TYPE_STANDARD );
    SetParamInfof( P_TAP, "Tap", FF_TYPE_EVENT );
    SetParamInfof( P_RESYNC, "Resync Bar", FF_TYPE_EVENT );
    SetParamInfof( P_AUTO, "Auto", FF_TYPE_EVENT );
    SetParamInfof( P_HALF, "Half", FF_TYPE_BOOLEAN );
    SetParamInfof( P_DOUBLE, "Double", FF_TYPE_BOOLEAN );
    SetParamInfof( P_BEATS, "Beats per Bar", FF_TYPE_STANDARD );
    SetParamInfof( P_INPUT, "Use Input Device", FF_TYPE_BOOLEAN );
    SetParamInfof( P_SEND_TEMPO, "Send Tempo", FF_TYPE_BOOLEAN );
    SetParamInfof( P_SEND_BAR, "Send Bar Sync", FF_TYPE_BOOLEAN );
}

BeatLockPlugin::~BeatLockPlugin() {
    stopCapture();
}

void BeatLockPlugin::startCapture() {
    capture_.start(
        v_[P_INPUT] > 0.5f,
        [this]( double rate ) {
            auto e = std::make_shared<pulse::BeatEngine>( rate );
            e->setBeatsPerBar( 2 + int( std::lround( v_[P_BEATS] * 6.0f ) ) );
            std::lock_guard<std::mutex> lk( engMx_ );
            engine_ = e;
        },
        [this]( const float* mono, size_t n ) {
            std::shared_ptr<pulse::BeatEngine> e;
            {
                std::lock_guard<std::mutex> lk( engMx_ );
                e = engine_;
            }
            if( e ) e->process( mono, n );
        } );
}

void BeatLockPlugin::stopCapture() {
    capture_.stop();
    std::lock_guard<std::mutex> lk( engMx_ );
    engine_.reset();
}

FFResult BeatLockPlugin::InitGL( const FFGLViewportStruct* vp ) {
    if( !shader_.Compile( kVertex, kFragment ) ) {
        DeInitGL();
        return FF_FAIL;
    }
    if( !quad_.Initialise() ) {
        DeInitGL();
        return FF_FAIL;
    }
    const char* host = std::getenv( "BEATLOCK_OSC_HOST" );
    const char* port = std::getenv( "BEATLOCK_OSC_PORT" );
    oscOpen_ = osc_.open( host ? host : "127.0.0.1", port ? std::atoi( port ) : 7000 );
    startCapture();
    // Jangan pernah kirim nullptr: implementasi dasar SDK mendereferensi vp (currentViewport = *vp).
    return CFFGLPlugin::InitGL( vp );
}

FFResult BeatLockPlugin::DeInitGL() {
    stopCapture();
    osc_.close();
    oscOpen_ = false;
    shader_.FreeGLResources();
    quad_.Release();
    return FF_SUCCESS;
}

void BeatLockPlugin::applyOctave() {
    double m = v_[P_HALF] > 0.5f ? 0.5 : ( v_[P_DOUBLE] > 0.5f ? 2.0 : 1.0 );
    withEngine( [&]( pulse::BeatEngine& e ) { e.setOctave( m ); } );
}

FFResult BeatLockPlugin::SetFloatParameter( unsigned int index, float value ) {
    if( index >= P_COUNT ) return FF_FAIL;
    float prev = v_[index];
    v_[index] = value;
    bool rising = value > 0.5f && prev <= 0.5f;

    switch( index ) {
        case P_TAP:    if( rising ) withEngine( []( pulse::BeatEngine& e ) { e.tap(); } ); break;
        case P_RESYNC: if( rising ) withEngine( []( pulse::BeatEngine& e ) { e.resync(); } ); break;
        case P_AUTO:   if( rising ) withEngine( []( pulse::BeatEngine& e ) { e.releaseManual(); } ); break;
        case P_HALF:
            if( rising ) v_[P_DOUBLE] = 0.f;
            applyOctave();
            break;
        case P_DOUBLE:
            if( rising ) v_[P_HALF] = 0.f;
            applyOctave();
            break;
        case P_BEATS: {
            int n = 2 + int( std::lround( value * 6.0f ) );
            withEngine( [&]( pulse::BeatEngine& e ) { e.setBeatsPerBar( n ); } );
            break;
        }
        case P_INPUT:
            if( ( value > 0.5f ) != ( prev > 0.5f ) ) {
                stopCapture();
                startCapture();
            }
            break;
        default: break;
    }
    return FF_SUCCESS;
}

float BeatLockPlugin::GetFloatParameter( unsigned int index ) {
    return index < P_COUNT ? v_[index] : 0.f;
}

void BeatLockPlugin::sendOsc( const pulse::BeatState& s ) {
    if( !oscOpen_ || !s.locked ) return;
    auto now = std::chrono::steady_clock::now();
    if( v_[P_SEND_TEMPO] > 0.5f ) {
        bool due = std::chrono::duration<double>( now - lastSend_ ).count() > 0.1;
        if( due && std::fabs( s.bpm - lastSentBpm_ ) > 0.05 ) {
            double bpm = std::max( kTempoMin, std::min( kTempoMax, s.bpm ) );
            float val = kTempoNormalized ? float( ( bpm - kTempoMin ) / ( kTempoMax - kTempoMin ) ) : float( bpm );
            osc_.send( pulse::osc::messageFloat( kAddrTempo, val ) );
            lastSentBpm_ = s.bpm;
            lastSend_ = now;
        }
    }
    if( v_[P_SEND_BAR] > 0.5f && s.beatInBar == 0 && s.beatPhase < 0.1 && s.beatCount != lastDownbeatSent_ ) {
        lastDownbeatSent_ = s.beatCount;
        osc_.send( pulse::osc::messageInt( kAddrResync, 1 ) );
        osc_.send( pulse::osc::messageInt( kAddrResync, 0 ) );
    }
}

FFResult BeatLockPlugin::ProcessOpenGL( ProcessOpenGLStruct* ) {
    pulse::BeatState s;
    withEngine( [&]( pulse::BeatEngine& e ) { s = e.state(); } );
    sendOsc( s );

    GLint vp[4] = { 0, 0, 1, 1 };
    glGetIntegerv( GL_VIEWPORT, vp );

    ScopedShaderBinding shaderBinding( shader_.GetGLID() );
    shader_.Set( "uRes", float( vp[2] ), float( vp[3] ) );
    shader_.Set( "uColor", v_[P_RED], v_[P_GREEN], v_[P_BLUE] );
    shader_.Set( "uEdge", v_[P_EDGE] );
    shader_.Set( "uPhase", float( s.beatPhase ) );
    shader_.Set( "uBeatInBar", float( s.beatInBar ) );
    shader_.Set( "uBeats", float( s.beatsPerBar ) );
    shader_.Set( "uTempoConf", s.tempoConfidence );
    shader_.Set( "uDownConf", s.downbeatConfidence );
    shader_.Set( "uBpm", float( s.bpm ) );
    shader_.Set( "uLocked", s.locked ? 1.f : 0.f );

    quad_.Draw();
    return FF_SUCCESS;
}
