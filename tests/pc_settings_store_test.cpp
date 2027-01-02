#include "pc_settings_store.h"
#include <windows.h>
#include <fstream>
#include <iostream>
#include <stdexcept>
using namespace outrun::pc_menu;
void Check(bool okay, const char* message) { if (!okay) throw std::runtime_error(message); }
int main() {
  const auto directory = std::filesystem::current_path()/
      ("pc-settings-test-"+std::to_string(GetCurrentProcessId())+"-"+std::to_string(GetTickCount64()));
  try {
    Check(std::filesystem::create_directory(directory), "Test directory exists");
    const auto path = directory/"pc-settings.toml";
    Check(!LoadSettings(path), "Missing file must use defaults");
    SaveSettings(path, {0,0,0});
    SettingsSession session(*LoadSettings(path));
    // Native Cancel reads the previously committed value, then calls setter(commit=1).
    // Staging alone must never change that getter or disk state.
    session.Stage(0,1); session.Stage(2,1);
    Check(session.Read(0)==0 && session.Read(2)==0, "Preview/staging changed committed values");
    Check(session.Changed(0) && !session.Changed(1), "Changed() must report only staged differences (restart prompt)");
    for (size_t i=0; i<SettingsValues{}.size(); ++i) session.Stage(i,session.Read(i));
    std::string error;
    Check(session.Accept(path,error) && *LoadSettings(path)==SettingsValues{0,0,0}, "Cancel persisted changes");
    session.Stage(0,1); session.Stage(1,2); session.Stage(2,1);
    Check(session.Accept(path,error), "Accept failed");
    Check(*LoadSettings(path)==SettingsValues{1,2,1}, "Restart reload mismatch");
    // Render Scale below 1x: saved as outrun_render_percent, and gone from the file again at 1x-3x.
    for (unsigned value = 0; value < kRenderScaleValues; ++value) {
      SettingsValues v{}; v[1] = value;
      SaveSettings(path, v);
      Check(*LoadSettings(path)==v, "Render Scale reload");
      Check(SavedHasKey(path, "outrun_render_percent")==(value >= 3), "Render percentage written at 1x or more");
      Check(RenderScaleChoice(RenderScaleChoice(value))==value, "Render Scale menu order");
    }
    Check(RenderScaleChoice(3)==0 && RenderScaleChoice(5)==2 && RenderScaleChoice(0)==3 && RenderScaleChoice(2)==5,
          "Render Scale menu runs from 25 % to 3x");
    // outrun_render_percent = 0 (RecompLauncher's 1x-3x): resolution_scale counts.
    { std::ofstream out(path); out << "fullscreen = false\nresolution_scale = 2\nshow_fps = false\noutrun_render_percent = 0\n"; }
    Check(LoadSettings(path).has_value() && (*LoadSettings(path))[1]==1, "outrun_render_percent = 0 refused");
    for (const char* bad : {"40", "100", "-1", "50\noutrun_render_percent = 50", "0\noutrun_render_percent = 0"}) {
      { std::ofstream out(path); out << "fullscreen = false\nresolution_scale = 1\nshow_fps = false\noutrun_render_percent = " << bad << '\n'; }
      bool rejected = false;
      try { LoadSettings(path); } catch (...) { rejected = true; }
      Check(rejected, "Invalid render percentage accepted");
    }
    // gpu = "auto" (RecompLauncher) reads like no gpu line.
    { std::ofstream out(path); out << "fullscreen = false\nresolution_scale = 1\nshow_fps = false\ngpu = \"auto\"\n"; }
    Check(LoadSettings(path).has_value() && (*LoadSettings(path))[7]==0, "gpu = auto refused");
    // Previous four-row prototype files remain readable, but VSync is discarded.
    for (const char* legacy : {"true", "false"}) {
      { std::ofstream out(path); out << "fullscreen = true\nresolution_scale = 3\nshow_fps = true\npresentation_vsync = " << legacy << '\n'; }
      auto expected=DefaultSettings();expected[0]=1;expected[1]=2;expected[2]=1;expected[3]=3;
      Check(*LoadSettings(path)==expected, "Legacy VSync changed retained settings");
    }
    {
      SettingsSession filters(SettingsValues{0,0,0,3,0});
      SaveSettings(path,{0,0,0,3,0});
      filters.Stage(4,2);
      Check(filters.Read(4)==0, "Filter preview changed committed value");
      filters.Stage(4,filters.Read(4));
      Check(filters.Accept(path,error) && (*LoadSettings(path))[4]==0, "Filter Cancel persisted preview");
      filters.Stage(4,2);
      Check(filters.Accept(path,error) && (*LoadSettings(path))[4]==2, "Filter Accept did not persist");
    }
    for(unsigned effect=0;effect<3;++effect) {
      SaveSettings(path, {0,0,0,3,effect});
      Check(*LoadSettings(path)==SettingsValues{0,0,0,3,effect}, "Filter persistence changed unrelated settings");
    }
    {
      SettingsSession aspect(SettingsValues{0,0,0,3,2,0});SaveSettings(path,{0,0,0,3,2,0});
      aspect.Stage(5,1);Check(aspect.Read(5)==0,"Aspect preview changed committed mode");
      aspect.Stage(5,0);Check(aspect.Accept(path,error) && (*LoadSettings(path))[5]==0,"Aspect Cancel failed");
      aspect.Stage(5,1);Check(aspect.Accept(path,error) && *LoadSettings(path)==SettingsValues{0,0,0,3,2,1},"Aspect Accept/reload changed other settings");
    }
    {
      // Picture and filtering rows: saved as the renderer's and SDK's cvars, read back.
      SettingsValues v{};v[8]=4;v[9]=3;v[10]=2;v[11]=0;v[12]=1;SaveSettings(path,v);
      Check(*LoadSettings(path)==v,"Filtering/AA/colour reload");
      { std::ifstream in(path); std::string saved((std::istreambuf_iterator<char>(in)), {});
        Check(saved.find("gpu_native_msaa = 8")!=std::string::npos && saved.find("color_saturation = 1.3")!=std::string::npos &&
              saved.find("gpu_native_texture_filtering = 4")!=std::string::npos,"Filtering/AA/colour not saved as cvars"); }
      { std::ofstream out(path); out << "fullscreen = false\nresolution_scale = 1\nshow_fps = false\ncolor_contrast = 1.12\ngpu_native_msaa = 3\n"; }
      bool bad=false;try{LoadSettings(path);}catch(...){bad=true;}
      Check(bad,"Invalid sample count accepted");
      { std::ofstream out(path); out << "fullscreen = false\nresolution_scale = 1\nshow_fps = false\ncolor_contrast = 1.12\n"; }
      Check((*LoadSettings(path))[11]==2 && (*LoadSettings(path))[9]==2,"Hand-edited colour or default AA wrong");
    }
    {
      // Renderer and graphics API: next launch, saved as the cvars they set.
      SettingsSession next(SettingsValues{0,0,0,3,2,0,0,0});SaveSettings(path,{0,0,0,3,2,0,0,0});
      next.Stage(7,1);
      Check(next.Read(7)==0,"API staging changed committed value");
      Check(next.Accept(path,error) && *LoadSettings(path)==SettingsValues{0,0,0,3,2,0,0,1},"API Accept/reload");
      { std::ifstream in(path); std::string saved((std::istreambuf_iterator<char>(in)), {});
        // The renderer stays an outrun.toml setting: never written here.
        Check(saved.find("gpu_native =")==std::string::npos && saved.find("gpu = \"vulkan\"")!=std::string::npos,"API not saved, or renderer saved"); }
      { std::ofstream out(path); out << "fullscreen = false\nresolution_scale = 1\nshow_fps = false\ngpu_native = false\n"; }
      Check((*LoadSettings(path))[6]==1,"Older file's renderer not read");
      { std::ofstream out(path); out << "fullscreen = false\nresolution_scale = 1\nshow_fps = false\ngpu = \"metal\"\n"; }
      bool rejected=false;try{LoadSettings(path);}catch(...){rejected=true;}
      Check(rejected,"Unknown graphics API accepted");
    }
    {
      // Graphics API: written only once picked, so "auto" stays in force.
      SaveSettings(path,{0,0,0,3,2,0,0,0},false);
      Check(SavedGraphicsApi(path)==SavedApi::None,"API written although not picked");
      Check(*LoadSettings(path)==SettingsValues{0,0,0,3,2,0,0,0},"File without gpu does not load");
      SettingsSession autoApi(SettingsValues{0,0,0,3,2,0,0,0},false);
      autoApi.Stage(0,1);Check(autoApi.Accept(path,error) && SavedGraphicsApi(path)==SavedApi::None && !autoApi.ApiChosen(),
                               "Other rows' Accept wrote the API");
      autoApi.Stage(7,1);autoApi.Stage(7,0);Check(autoApi.Accept(path,error) && SavedGraphicsApi(path)==SavedApi::None,
                                                  "API changed and back counted as picked");
      autoApi.Stage(7,1);Check(autoApi.Accept(path,error) && SavedGraphicsApi(path)==SavedApi::Chosen && autoApi.ApiChosen(),
                               "Picked API not written");
      autoApi.Stage(7,0);Check(autoApi.Accept(path,error) && SavedGraphicsApi(path)==SavedApi::Chosen && (*LoadSettings(path))[7]==0,
                               "Picked Direct3D 12 not kept");
      { std::ofstream out(path); out << "# OutRun PC display settings.\nfullscreen = false\nresolution_scale = 1\nshow_fps = false\ngpu = \"d3d12\"\n"; }
      Check(SavedGraphicsApi(path)==SavedApi::Legacy,"0.9.0 file not recognised");
      Check(SavedGraphicsApi(directory/"missing.toml")==SavedApi::None,"Missing file has an API");
    }
    {
      // Aspect Ratio (0 Auto ... 5 32:9) as outrun_aspect, HUD Position as outrun_hud_position; files from before
      // Auto have outrun_aspect_ratio (0 16:9, now Auto; 1 4:3), which outrun_aspect wins over.
      SettingsValues v{};v[5]=4;v[15]=1;SaveSettings(path,v);
      { std::ifstream in(path); std::string saved((std::istreambuf_iterator<char>(in)), {});
        Check(saved.find("outrun_aspect = 4")!=std::string::npos && saved.find("outrun_hud_position = 1")!=std::string::npos &&
              saved.find("outrun_aspect_ratio")==std::string::npos,"Aspect Ratio / HUD Position not saved as their cvars"); }
      Check(*LoadSettings(path)==v,"Aspect Ratio / HUD Position reload");
      const char* head="fullscreen = false\nresolution_scale = 1\nshow_fps = false\n";
      { std::ofstream out(path); out << head << "outrun_aspect_ratio = 1\n"; }
      Check((*LoadSettings(path))[5]==1 && (*LoadSettings(path))[15]==0,"Older 4:3 file");
      { std::ofstream out(path); out << head << "outrun_aspect_ratio = 0\n"; }
      Check((*LoadSettings(path))[5]==0,"Older 16:9 file not Auto");
      { std::ofstream out(path); out << head << "outrun_aspect = 3\noutrun_aspect_ratio = 1\n"; }
      Check((*LoadSettings(path))[5]==3,"outrun_aspect does not win over the older key");
      for (const char* bad : {"outrun_aspect = 6", "outrun_aspect = x", "outrun_aspect = ", "outrun_aspect_ratio = 2",
                              "outrun_hud_position = 2", "outrun_hud_position = edges"}) {
        { std::ofstream out(path); out << head << bad << "\n"; }
        bool rejected=false;try{LoadSettings(path);}catch(...){rejected=true;}
        Check(rejected,"Invalid aspect / HUD position accepted");
      }
    }
    {
      // Reflections (pause menu Settings): 0 Original (the default, absent from older files), 1 High, 2 Ultra.
      SettingsValues v{};v[16]=2;SaveSettings(path,v);
      { std::ifstream in(path); std::string saved((std::istreambuf_iterator<char>(in)), {});
        Check(saved.find("outrun_reflections = 2")!=std::string::npos,"Reflections not saved as its cvar"); }
      Check(*LoadSettings(path)==v,"Reflections reload");
      const char* head="fullscreen = false\nresolution_scale = 1\nshow_fps = false\n";
      { std::ofstream out(path); out << head; }
      Check((*LoadSettings(path))[16]==0,"Older file without Reflections is not Original");
      for (const char* bad : {"outrun_reflections = 3", "outrun_reflections = high", "outrun_reflections = "}) {
        { std::ofstream out(path); out << head << bad << "\n"; }
        bool rejected=false;try{LoadSettings(path);}catch(...){rejected=true;}
        Check(rejected,"Invalid reflections accepted");
      }
    }
    {
      // Vehicle Detail (Settings): 0 Original (the default, absent from older files), 1 High, 2 Ultra.
      SettingsValues v{};v[20]=2;SaveSettings(path,v);
      { std::ifstream in(path); std::string saved((std::istreambuf_iterator<char>(in)), {});
        Check(saved.find("outrun_vehicle_detail = 2")!=std::string::npos,"Vehicle detail not saved as its cvar"); }
      Check(*LoadSettings(path)==v,"Vehicle detail reload");
      const char* head="fullscreen = false\nresolution_scale = 1\nshow_fps = false\n";
      { std::ofstream out(path); out << head; }
      Check((*LoadSettings(path))[20]==0,"Older file without a vehicle detail is not Original");
      for (const char* bad : {"outrun_vehicle_detail = 3", "outrun_vehicle_detail = high", "outrun_vehicle_detail = "}) {
        { std::ofstream out(path); out << head << bad << "\n"; }
        bool rejected=false;try{LoadSettings(path);}catch(...){rejected=true;}
        Check(rejected,"Invalid vehicle detail accepted");
      }
    }
    {
      // Bloom (Settings): On (the default, absent from older files) or Off, saved as the cvar's true / false.
      Check(DefaultSettings()[21]==1,"Bloom is not on by default");
      SettingsValues v=DefaultSettings();v[21]=0;SaveSettings(path,v);
      { std::ifstream in(path); std::string saved((std::istreambuf_iterator<char>(in)), {});
        Check(saved.find("outrun_bloom = false")!=std::string::npos,"Bloom not saved as its cvar"); }
      Check(*LoadSettings(path)==v,"Bloom reload");
      v[21]=1;SaveSettings(path,v);
      Check((*LoadSettings(path))[21]==1,"Bloom On reload");
      const char* head="fullscreen = false\nresolution_scale = 1\nshow_fps = false\n";
      { std::ofstream out(path); out << head; }
      Check((*LoadSettings(path))[21]==1,"Older file without bloom is not On");
      for (const char* bad : {"outrun_bloom = 1", "outrun_bloom = off", "outrun_bloom = "}) {
        { std::ofstream out(path); out << head << bad << "\n"; }
        bool rejected=false;try{LoadSettings(path);}catch(...){rejected=true;}
        Check(rejected,"Invalid bloom accepted");
        }
      }
    {
      // Car Shadows (row 22): 0 Original (the default, absent from older files), 1 High, 2 Ultra; a bad value is
      // refused (strict) or left out, which means Original (the forgiving load the game uses).
      SettingsValues v=DefaultSettings();v[22]=1;SaveSettings(path,v);
      { std::ifstream in(path); std::string saved((std::istreambuf_iterator<char>(in)), {});
        Check(saved.find("outrun_car_shadows = 1")!=std::string::npos,"Car shadows not saved as its cvar"); }
      Check(*LoadSettings(path)==v,"Car shadows reload");
      const char* head="fullscreen = false\nresolution_scale = 1\nshow_fps = false\n";
      { std::ofstream out(path); out << head; }
      Check((*LoadSettings(path))[22]==0,"Older file without car shadows is not Original");
      for (const char* bad : {"outrun_car_shadows = 3", "outrun_car_shadows = ultra", "outrun_car_shadows = "}) {
        { std::ofstream out(path); out << head << bad << "\n"; }
        bool rejected=false;try{LoadSettings(path);}catch(...){rejected=true;}
        Check(rejected,"Invalid car shadows accepted");
        LoadReport report;
        const auto loaded = LoadSettings(path, report);
        Check(loaded && (*loaded)[22]==0 && !report.warnings.empty(),"Invalid car shadows not left out as Original");
      }
    }
    {
      // Sun Highlights (row 35, setter 1059): 0 Off (the default, absent from older files) or 1 On; a bad value is
      // refused (strict) or left out, which means Off.
      Check(DefaultSettings()[kSunHighlightsRow]==0,"Sun highlights are not off by default");
      SettingsValues v=DefaultSettings();v[kSunHighlightsRow]=1;SaveSettings(path,v);
      { std::ifstream in(path); std::string saved((std::istreambuf_iterator<char>(in)), {});
        Check(saved.find("outrun_sun_highlights = 1\n")!=std::string::npos,"Sun highlights not saved as its cvar"); }
      Check(*LoadSettings(path)==v,"Sun highlights reload");
      const char* head="fullscreen = false\nresolution_scale = 1\nshow_fps = false\n";
      { std::ofstream out(path); out << head; }
      Check((*LoadSettings(path))[kSunHighlightsRow]==0,"Older file without sun highlights is not Off");
      // The keys without a row of their own (outrun_aspect_ratio, presentation_vsync, outrun_texture_pack) set no row
      // of the longer list: 30-34 (kept free) stay 0.
      { std::ofstream out(path); out << head << "outrun_aspect_ratio = 1\npresentation_vsync = true\noutrun_texture_pack = \"\"\n"
            "outrun_sun_highlights = 1\n"; }
      const auto both = *LoadSettings(path);
      Check(both[5]==1 && both[kSunHighlightsRow]==1,"Sun highlights clash with older keys");
      for (size_t i = kOpenDumpsRow+1; i < kSunHighlightsRow; ++i) Check(both[i]==0,"An older key set a free row");
      for (const char* bad : {"outrun_sun_highlights = 2", "outrun_sun_highlights = true", "outrun_sun_highlights = "}) {
        { std::ofstream out(path); out << head << bad << "\n"; }
        bool rejected=false;try{LoadSettings(path);}catch(...){rejected=true;}
        Check(rejected,"Invalid sun highlights accepted");
        LoadReport report;
        const auto loaded = LoadSettings(path, report);
        Check(loaded && (*loaded)[kSunHighlightsRow]==0 && !report.warnings.empty(),"Invalid sun highlights not left out as Off");
      }
      Check(KnownSettingsKey("outrun_sun_highlights"),"KnownSettingsKey (Sun Highlights)");
    }
    {
      // V-Sync (Graphics): the SDK's vsync cvar; on when absent (older files: outrun.toml's vsync = true).
      SettingsValues v=DefaultSettings();v[17]=0;SaveSettings(path,v);
      { std::ifstream in(path); std::string saved((std::istreambuf_iterator<char>(in)), {});
        Check(saved.find("vsync = false")!=std::string::npos && saved.find("presentation_vsync")==std::string::npos,
              "V-Sync not saved as its cvar"); }
      Check(*LoadSettings(path)==v,"V-Sync reload");
      const char* head="fullscreen = false\nresolution_scale = 1\nshow_fps = false\n";
      { std::ofstream out(path); out << head; }
      Check((*LoadSettings(path))[17]==1,"Older file without V-Sync is not on");
      { std::ofstream out(path); out << head << "presentation_vsync = false\n"; }
      Check((*LoadSettings(path))[17]==1,"The removed presentation_vsync changes V-Sync");
      for (const char* bad : {"vsync = 1", "vsync = off", "vsync = "}) {
        { std::ofstream out(path); out << head << bad << "\n"; }
        bool rejected=false;try{LoadSettings(path);}catch(...){rejected=true;}
        Check(rejected,"Invalid V-Sync accepted");
      }
    }
    {
      // Smooth Foliage and Smooth Picture (Graphics): off when absent; saved as their cvars.
      const char* head="fullscreen = false\nresolution_scale = 1\nshow_fps = false\n";
      { std::ofstream out(path); out << head; }
      Check((*LoadSettings(path))[18]==0 && (*LoadSettings(path))[19]==0,"Older file without smoothing is not off");
      SettingsValues v=DefaultSettings();v[18]=1;v[19]=1;SaveSettings(path,v);
      { std::ifstream in(path); std::string saved((std::istreambuf_iterator<char>(in)), {});
        Check(saved.find("gpu_native_smooth_foliage = true")!=std::string::npos &&
              saved.find("gpu_native_post_aa = 1")!=std::string::npos,"Smoothing not saved as its cvars"); }
      Check(*LoadSettings(path)==v,"Smoothing reload");
      for (const char* bad : {"gpu_native_post_aa = 3", "gpu_native_post_aa = x", "gpu_native_smooth_foliage = 1"}) {
        { std::ofstream out(path); out << head << bad << "\n"; }
        bool rejected=false;try{LoadSettings(path);}catch(...){rejected=true;}
        Check(rejected,"Invalid smoothing value accepted");
      }
    }
    {
      // Frame Rate (Graphics > FPS (experimental)): saved as outrun_frame_rate; Frame Smoothing files converted; any 0-1000 read
      // as the nearest row.
      SettingsValues v{};v[14]=3;SaveSettings(path,v);
      { std::ifstream in(path); std::string saved((std::istreambuf_iterator<char>(in)), {});
        Check(saved.find("outrun_frame_rate = 144")!=std::string::npos && saved.find("outrun_frame_smoothing")==std::string::npos,
              "Frame Rate not saved as its cvar"); }
      Check((*LoadSettings(path))[14]==3,"Frame Rate reload");
      v[14]=7;SaveSettings(path,v);Check((*LoadSettings(path))[14]==7,"Unlimited reload");
      v[14]=8;SaveSettings(path,v);Check((*LoadSettings(path))[14]==8,"Display Refresh Rate reload");
      const char* head="fullscreen = false\nresolution_scale = 1\nshow_fps = false\n";
      const unsigned legacy[5]={0,8,2,5,6};
      for (unsigned i=0;i<5;++i) {
        { std::ofstream out(path); out << head << "outrun_frame_smoothing = " << i << "\n"; }
        Check((*LoadSettings(path))[14]==legacy[i] && SavedHasKey(path,"outrun_frame_smoothing") &&
              !SavedHasKey(path,"outrun_frame_rate"),"Frame Smoothing file not converted");
      }
      { std::ofstream out(path); out << head << "outrun_frame_rate = 100\n"; }
      Check((*LoadSettings(path))[14]==1 && kFrameRates[1]==90,"Hand-edited frame rate not the nearest row");
      { std::ofstream out(path); out << head << "outrun_frame_rate = 30\n"; }
      Check((*LoadSettings(path))[14]==0,"Frame rate under 60 not shown as 60");
      for (const char* bad : {"-1", "1001", "fast", "", "12.5"}) {
        { std::ofstream out(path); out << head << "outrun_frame_rate = " << bad << "\n"; }
        bool rejected=false;try{LoadSettings(path);}catch(...){rejected=true;}
        Check(rejected,"Invalid frame rate accepted");
      }
      { std::ofstream out(path); out << head << "outrun_frame_rate = 120\noutrun_frame_smoothing = 2\n"; }
      bool twice=false;try{LoadSettings(path);}catch(...){twice=true;}
      Check(twice,"Frame Rate and Frame Smoothing both accepted");
      Check(FrameRateRow(0)==7 && FrameRateRow(1)==8 && FrameRateRow(60)==0 && FrameRateRow(240)==6 && FrameRateRow(1000)==6 &&
            FrameRateRow(150)==3,"Frame rate rows");
    }
    {
      // Textures card: AI textures, the pack (by folder name), dumps; the Open rows are never saved.
      SetTexturePacks({"Alpha", "Beta"});
      SettingsValues v{};v[kAiTexturesRow]=2;v[kTexturePackRow]=3;v[kDumpRow]=1;v[kDumpFormatRow]=1;SaveSettings(path,v);
      { std::ifstream in(path); std::string saved((std::istreambuf_iterator<char>(in)), {});
        Check(saved.find("outrun_ai_textures = 4\n")!=std::string::npos &&
              saved.find("outrun_custom_textures = true\n")!=std::string::npos &&
              saved.find("outrun_texture_pack = \"Beta\"\n")!=std::string::npos &&
              saved.find("outrun_dump_textures = true\n")!=std::string::npos &&
              saved.find("outrun_texture_dump_format = 1\n")!=std::string::npos, "Textures card keys not written"); }
      Check(*LoadSettings(path)==v,"Textures card reload");
      v[kTexturePackRow]=1;SaveSettings(path,v);Check(*LoadSettings(path)==v,"Texture pack All reload");
      // Dump all textures (row 23, an action like the Open rows): never saved, read back as 0.
      { SettingsValues d=v;d[kDumpAllRow]=1;d[kOpenDumpsRow]=1;SaveSettings(path,d);
        const auto back=*LoadSettings(path);Check(back[kDumpAllRow]==0 && back[kOpenDumpsRow]==0 && back==v,"Dump all textures row saved"); }
      // A saved pack whose folder is gone stays chosen (it is added to the list).
      SetTexturePacks({"Alpha"});
      { std::ofstream out(path); out << "fullscreen = false\nresolution_scale = 1\nshow_fps = false\n"
            "outrun_custom_textures = true\noutrun_texture_pack = \"Gone\"\n"; }
      Check((*LoadSettings(path))[kTexturePackRow]==3 && TexturePacks().size()==2 && TexturePacks()[1]=="Gone", "Missing pack folder lost");
      for (const char* bad : {"outrun_ai_textures = 3\n", "outrun_texture_pack = Beta\n", "outrun_texture_pack = \"a\\\\b\"\n",
                              "outrun_texture_dump_format = 2\n"}) {
        { std::ofstream out(path); out << "fullscreen = false\nresolution_scale = 1\nshow_fps = false\n" << bad; }
        bool rejected = false;
        try { LoadSettings(path); } catch (...) { rejected = true; }
        Check(rejected, "Invalid Textures card value accepted");
      }
      SetTexturePacks({});
      // A file saved by 0.9.3b (no Textures keys): every Textures row Off, nothing else changed.
      { std::ofstream out(path); out << "fullscreen = false\nresolution_scale = 2\nshow_fps = true\noutrun_window_resolution = 1\n"
            "outrun_present_filter = 0\noutrun_aspect = 0\ngpu_native_texture_filtering = 2\ngpu_native_msaa = 4\n"
            "color_saturation = 1.0\ncolor_contrast = 1.0\ncolor_black_level = 0.0\noutrun_hud = 2\noutrun_frame_rate = 60\n"
            "outrun_hud_position = 0\noutrun_reflections = 1\nvsync = true\noutrun_button_prompts = 0\n"
            "outrun_controller_icons = 0\n"; }
      const auto old093b = *LoadSettings(path);
      Check(old093b[kAiTexturesRow]==0 && old093b[kTexturePackRow]==0 && old093b[kDumpRow]==0 && old093b[kDumpFormatRow]==0 &&
            old093b[1]==1 && old093b[2]==1 && old093b[13]==2 && old093b[16]==1 && old093b[17]==1, "0.9.3b file with Textures rows");
      for (size_t i = 18; i < kAiTexturesRow; ++i) Check(old093b[i]==(i==21 ? 1u : 0u), "Unused rows not 0 (Bloom: On)");
    }
    SaveSettings(path, {0,0,0,3});
    Check(*LoadSettings(path)==SettingsValues{0,0,0,3}, "Output size changed render scale");
    SaveSettings(path, {1,2,1});
    { std::ifstream in(path); std::string saved((std::istreambuf_iterator<char>(in)), {});
      Check(saved.find("presentation_vsync")==std::string::npos, "Removed option was written to disk"); }
    // A reader denying replacement reproduces a real save failure on Windows.
    HANDLE locked = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    Check(locked != INVALID_HANDLE_VALUE, "Cannot lock saved settings");
    session.Stage(0,0);
    const auto accepted = session.Accept(path,error);
    CloseHandle(locked);
    Check(!accepted && !error.empty(), "Locked write reported success");
    Check(session.Read(0)==1 && *LoadSettings(path)==SettingsValues{1,2,1}, "Failed save destroyed committed settings");
    for (const auto& entry : std::filesystem::directory_iterator(directory)) {
      Check(entry.path()==path, "Staging file leaked");
    }
    for (const char* malformed : {"fullscreen = true\n", "fullscreen = true\nresolution_scale = 1\nshow_fps = false\npresentation_vsync = invalid\n",
          "fullscreen = true\nresolution_scale = 1\nshow_fps = false\npresentation_vsync = true\npresentation_vsync = false\n", "fullscreen = true\nresolution_scale = 9\nshow_fps = false\n",
          "fullscreen = true\nresolution_scale = 1\nshow_fps = false\nfullscreen = false\n"}) {
      { std::ofstream out(path); out << malformed; }
      bool rejected = false;
      try { LoadSettings(path); } catch (...) { rejected = true; }
      Check(rejected, "Malformed settings accepted");
    }
    {
      // Game language (Setup screen): optional, validated, kept by the pause menu's Accept.
      const char* base = "fullscreen = false\nresolution_scale = 1\nshow_fps = false\n";
      { std::ofstream out(path); out << base; }
      SettingsSession lang(*LoadSettings(path));
      lang.Stage(2,1);
      Check(lang.Accept(path,error), "Accept without a language failed");
      { std::ifstream in(path); std::string saved((std::istreambuf_iterator<char>(in)), {});
        Check(saved.find("user_language")==std::string::npos, "Language written when none was picked"); }
      for (const char* id : {"1", "3", "4", "5", "6"}) {
        { std::ofstream out(path); out << base << "user_language = " << id << '\n'; }
        Check(LoadSettings(path).has_value(), "Valid language refused");
        SettingsSession keep(*LoadSettings(path));
        keep.Stage(0,1);
        Check(keep.Accept(path,error) && (*LoadSettings(path))[0]==1, "Accept with a language failed");
        std::ifstream in(path); std::string saved((std::istreambuf_iterator<char>(in)), {});
        Check(saved.find(std::string("user_language = ")+id+"\n")!=std::string::npos, "Accept dropped the language");
      }
      for (const char* bad : {"0", "2", "7", "12", "spanish", ""}) {
        { std::ofstream out(path); out << base << "user_language = " << bad << '\n'; }
        bool rejected=false;try{LoadSettings(path);}catch(...){rejected=true;}
        Check(rejected, "Invalid language accepted");
      }
      { std::ofstream out(path); out << base << "user_language = 5\nuser_language = 4\n"; }
      bool twice=false;try{LoadSettings(path);}catch(...){twice=true;}
      Check(twice, "Duplicate language accepted");
    }
    {
      // Steering wheel (Setup screen): optional true/false, kept by Accept, never written when absent.
      const char* base = "fullscreen = false\nresolution_scale = 1\nshow_fps = false\n";
      { std::ofstream out(path); out << base << "outrun_wheel = true\n"; }
      Check(LoadSettings(path).has_value(), "Steering wheel setting refused");
      SettingsSession keep(*LoadSettings(path));
      keep.Stage(2,1);
      Check(keep.Accept(path,error), "Accept with the wheel failed");
      { std::ifstream in(path); std::string saved((std::istreambuf_iterator<char>(in)), {});
        Check(saved.find("outrun_wheel = true\n")!=std::string::npos, "Accept dropped the wheel"); }
      { std::ofstream out(path); out << base << "outrun_wheel = false\n"; }
      Check(LoadSettings(path).has_value(), "outrun_wheel = false refused");
      for (const char* bad : {"1", "yes", ""}) {
        { std::ofstream out(path); out << base << "outrun_wheel = " << bad << '\n'; }
        bool rejected=false;try{LoadSettings(path);}catch(...){rejected=true;}
        Check(rejected, "Invalid wheel setting accepted");
      }
      { std::ofstream out(path); out << base; }
      SettingsSession none(*LoadSettings(path));
      none.Stage(2,1);
      Check(none.Accept(path,error), "Accept without the wheel failed");
      std::ifstream in(path); std::string saved((std::istreambuf_iterator<char>(in)), {});
      Check(saved.find("outrun_wheel")==std::string::npos, "Wheel written when never turned on");
    }
    {
      // Forgiving load (pc_menu.cpp): one bad line, an unknown key, a repeated key and a line without '=' are each
      // left out with a warning naming the line; the rest load, and the next Accept keeps the unknown key's line.
      { std::ofstream out(path); out << "fullscreen = true\nresolution_scale = 7\nshow_fps = true\n"
                                     << "outrun_future_option = 3   # a newer version's\noutrun_hud = 2\n"
                                     << "outrun_hud = 1\nnot a setting\ngpu_native_msaa = 8\n"; }
      bool strict=false;try{LoadSettings(path);}catch(...){strict=true;}
      Check(strict, "Strict load accepted a bad line");
      LoadReport report;
      const auto loaded = LoadSettings(path, report);
      Check(loaded.has_value(), "Forgiving load refused the file");
      SettingsValues expected = DefaultSettings();
      expected[0]=1; expected[2]=1; expected[3]=0; expected[13]=2; expected[9]=3;
      Check(*loaded==expected, "Forgiving load lost good lines or kept a bad one");
      Check(report.warnings.size()==4, "Forgiving load: not one warning per bad line");
      Check(report.warnings[0].find("line 2 (resolution_scale = 7)")!=std::string::npos &&
            report.warnings[1].find("outrun_future_option")!=std::string::npos &&
            report.warnings[2].find("line 6 (outrun_hud = 1)")!=std::string::npos &&
            report.warnings[3].find("not a setting")!=std::string::npos, "Warnings don't name their lines");
      const std::vector<std::pair<std::string,std::string>> taken =
          {{"fullscreen","true"},{"show_fps","true"},{"outrun_hud","2"},{"gpu_native_msaa","8"}};
      Check(report.taken==taken, "Forgiving load: lines taken wrong");
      SettingsSession keep(*loaded);
      keep.Stage(15,1);
      Check(keep.Accept(path,error), "Accept after a forgiving load failed");
      std::ifstream in(path); std::string saved((std::istreambuf_iterator<char>(in)), {});
      Check(saved.find("outrun_future_option = 3   # a newer version's\n")!=std::string::npos,
            "Accept lost a key it doesn't know");
      Check(saved.find("not a setting")==std::string::npos && saved.find("resolution_scale = 1\n")!=std::string::npos,
            "Accept kept a bad line");
      Check(LoadSettings(path,report).has_value() && report.warnings.size()==1 && (*LoadSettings(path,report))[15]==1,
            "Saved file doesn't reload with only the unknown key left out");
      Check(!KnownSettingsKey("outrun_future_option") && KnownSettingsKey("outrun_wheel"), "KnownSettingsKey");
    }
    {
      // Extra courses: outrun_course_set (0-3, the menu's) and the paths of the player's own copies (Setup's): checked,
      // absent from files that never had them, kept by every Accept.
      const char* base = "fullscreen = false\nresolution_scale = 1\nshow_fps = false\n";
      const auto text = [&] { std::ifstream in(path); return std::string((std::istreambuf_iterator<char>(in)), {}); };
      const char* const folder = "extra_c2c_folder = \"D:\\\\Games #1\\\\Coast 2 Coast\"\n";  // D:\\Games #1\\Coast 2 Coast
      const char* const image = "extra_or2_image = \"\\\\\\\\nas\\\\iso\\\\OutRun 2 \xC3\xA9.iso\"\n";  // \\\\nas\\iso\\...
      { std::ofstream out(path); out << base; }
      SettingsSession none(*LoadSettings(path));
      none.Stage(2,1);
      Check(none.Accept(path,error) && text().find("extra_")==std::string::npos && text().find("outrun_course_set")==std::string::npos,
            "Extra courses keys written when never set");
      { std::ofstream out(path); out << base << "outrun_course_set = 2   # Scud Race\n" << folder << image; }
      Check(LoadSettings(path).has_value(), "Extra courses keys refused");
      LoadReport report;
      Check(LoadSettings(path,report).has_value() && report.warnings.empty() && report.taken.size()==6, "Extra courses keys warned about");
      Check(report.taken[3]==std::pair<std::string,std::string>("outrun_course_set","2") &&
            report.taken[4]==std::pair<std::string,std::string>("extra_c2c_folder","\"D:\\Games #1\\Coast 2 Coast\"") &&
            report.taken[5].second=="\"\\\\nas\\iso\\OutRun 2 \xC3\xA9.iso\"", "Paths not taken as plain text");
      SettingsSession keep(*LoadSettings(path));
      keep.Stage(2,1);
      Check(keep.Accept(path,error) && text().find("outrun_course_set = 2\n")!=std::string::npos && text().find(folder)!=std::string::npos &&
            text().find(image)!=std::string::npos, "Accept dropped the extra courses keys");
      Check(LoadSettings(path).has_value(), "Saved extra courses file does not reload");
      { std::ofstream out(path); out << base << "extra_c2c_folder = \"\"\noutrun_course_set = 0\n"; }
      Check(LoadSettings(path).has_value(), "Empty folder or Original refused");
      const std::string tooLong = "extra_c2c_folder = \"" + std::string(1025,'x') + "\"";
      for (const std::string& bad : {std::string("outrun_course_set = 4"), std::string("outrun_course_set = -1"), std::string("outrun_course_set = "),
                                     std::string("outrun_course_set = \"1\""), std::string("outrun_course_set = 1\noutrun_course_set = 1"),
                                     std::string("extra_c2c_folder = D:\\\\Games"), std::string("extra_c2c_folder = \"D:\\Games\""),
                                     std::string("extra_c2c_folder = \"D:\\\\Games\\\""), std::string("extra_c2c_folder = \"a\"b\""),
                                     std::string("extra_c2c_folder = \""), std::string("extra_or2_image = true"), tooLong,
                                     std::string("extra_or2_image = \"a\"\nextra_or2_image = \"b\"")}) {
        { std::ofstream out(path); out << base << bad << '\n'; }
        bool rejected=false;try{LoadSettings(path);}catch(...){rejected=true;}
        Check(rejected, "Invalid extra courses value accepted");
        Check(LoadSettings(path,report).has_value() && report.warnings.size()==1, "Invalid extra courses value cost more than its line");
      }
      Check(KnownSettingsKey("outrun_course_set") && KnownSettingsKey("extra_c2c_folder") && KnownSettingsKey("extra_or2_image"), "KnownSettingsKey");
      // Two long paths don't make the file too large to read.
      { std::ofstream out(path); out << base << "extra_c2c_folder = \"" << std::string(1024,'x') << "\"\nextra_or2_image = \"" << std::string(1024,'y') << "\"\n"; }
      SettingsSession large(*LoadSettings(path));
      large.Stage(2,1);
      Check(large.Accept(path,error) && LoadSettings(path).has_value() && text().find(std::string(1024,'y'))!=std::string::npos, "Long paths lost");
      // A '#' inside a texture pack's name is part of it.
      SetTexturePacks({"Pack #1"});
      SettingsValues pack = DefaultSettings(); pack[kTexturePackRow]=2; SaveSettings(path,pack);
      Check(*LoadSettings(path)==pack, "Texture pack name cut at #");
      SetTexturePacks({});
    }
    std::filesystem::remove(path);
    std::filesystem::remove(directory);
    std::cout << "PASS: staged/committed separation, Cancel, atomic Accept/reload, locked-file preservation, legacy VSync migration, renderer/API, API written only once picked, Textures card, malformed input, game language, steering wheel, forgiving load, extra courses\n";
    return 0;
  } catch (const std::exception& e) { std::cerr << e.what() << " (evidence: " << directory << ")\n"; return 1; }
}
