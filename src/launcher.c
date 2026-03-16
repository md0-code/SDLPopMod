#include "database.h"
#include "downloader.h"
#include "ini_manager.h"
#include "saves.h"
#include "scraper.h"
#include "ui.h"
#include "util.h"

#include <SDL.h>

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

typedef struct {
    const char *data_dir;
    const char *sdlpop_exe;
    const char *ini_path;
} AppContext;

static void print_usage(FILE *stream) {
    fprintf(stream,
            "Usage: sdlpopmod [--data-dir DIR] [--sdlpop-exe PATH] [--ini PATH] --browser\n"
            "       sdlpopmod [--data-dir DIR] --sync\n"
            "       sdlpopmod [--data-dir DIR] --download MOD_ID\n");
}

static int do_sync(const char *data_dir) {
    char *cache_dir = NULL;
    char *cache_path = NULL;
    char *db_path = NULL;
    char *xml = NULL;
    ModMetadata *mods = NULL;
    int count = 0;
    int result = 1;
    char *fetched_at = NULL;

    cache_dir = util_path_join(data_dir, "cache");
    cache_path = util_path_join(cache_dir, "mods.xml");
    db_path = util_path_join(data_dir, "sdlpopmod.db");
    if (!cache_dir || !cache_path || !db_path) {
        goto cleanup;
    }

    if (util_mkdir_p(data_dir) != 0 || util_mkdir_p(cache_dir) != 0) {
        goto cleanup;
    }

    if (db_open(data_dir) != 0 || db_migrate() != 0) {
        goto cleanup;
    }

    xml = scraper_fetch_mods_xml(cache_path);
    if (!xml) {
        goto cleanup;
    }

    if (scraper_parse_mods_xml(xml, &mods, &count) != 0) {
        goto cleanup;
    }

    fetched_at = util_iso8601_now();
    if (!fetched_at) {
        goto cleanup;
    }

    if (db_upsert_mods(mods, count, fetched_at) != 0) {
        goto cleanup;
    }
    if (db_set_setting("last_xml_fetch", fetched_at) != 0) {
        goto cleanup;
    }

    printf("Synced %d mods into %s\n", count, db_path);
    result = 0;

cleanup:
    if (result != 0) {
        fprintf(stderr, "Sync failed.\n");
    }
    mod_metadata_array_free(mods, count);
    free(fetched_at);
    free(xml);
    free(cache_dir);
    free(cache_path);
    free(db_path);
    db_close();
    return result;
}

static int reopen_database(const char *data_dir) {
    if (db_open(data_dir) != 0 || db_migrate() != 0) {
        return -1;
    }
    return 0;
}

static void noop_progress(const char *label, long long current, long long total, void *userdata) {
    (void)userdata;
    if (total > 0) {
        fprintf(stderr, "%s: %lld/%lld\r", label, current, total);
    } else {
        fprintf(stderr, "%s: %lld\r", label, current);
    }
}

static int do_download(const char *data_dir, const char *mod_id) {
    char *mods_dir = NULL;
    char *mod_dir = NULL;
    char *archive_path = NULL;
    char *extracted_path = NULL;
    char *screenshots_dir = NULL;
    ModMetadata mod;
    int i;
    int result = 1;
    char *downloaded_at = NULL;

    memset(&mod, 0, sizeof(mod));

    if (db_open(data_dir) != 0 || db_migrate() != 0) {
        goto cleanup;
    }

    if (db_get_mod(mod_id, &mod) != 0) {
        fprintf(stderr, "Mod %s not found in local database. Run --sync first.\n", mod_id);
        goto cleanup;
    }

    mods_dir = util_path_join(data_dir, "mods");
    mod_dir = util_path_join(mods_dir, mod_id);
    archive_path = util_path_join(mod_dir, "archive.zip");
    extracted_path = util_path_join(mod_dir, "extracted");
    screenshots_dir = util_path_join(mod_dir, "screenshots");
    if (!mods_dir || !mod_dir || !archive_path || !extracted_path || !screenshots_dir) {
        goto cleanup;
    }

    if (util_mkdir_p(mod_dir) != 0) {
        goto cleanup;
    }

    if (scraper_download_mod(mod_id, archive_path, noop_progress, NULL) != 0) {
        fprintf(stderr, "\nFailed to download mod %s\n", mod_id);
        goto cleanup;
    }
    fprintf(stderr, "\n");

    if (downloader_extract(archive_path, extracted_path) != 0) {
        fprintf(stderr, "Failed to extract %s\n", archive_path);
        goto cleanup;
    }

    if (scraper_download_screenshots(mod_id, mod.n_screenshots, screenshots_dir) != 0) {
        fprintf(stderr, "Failed to download screenshots for %s\n", mod_id);
        goto cleanup;
    }

    downloaded_at = util_iso8601_now();
    if (!downloaded_at) {
        goto cleanup;
    }

    if (db_mark_downloaded(mod_id, 2, downloaded_at, extracted_path) != 0) {
        goto cleanup;
    }

    for (i = 1; i <= mod.n_screenshots; ++i) {
        char filename[32];
        char *local_path;
        snprintf(filename, sizeof(filename), "%d.png", i);
        local_path = util_path_join(screenshots_dir, filename);
        if (!local_path) {
            goto cleanup;
        }
        if (util_file_exists(local_path) && db_set_screenshot_path(mod_id, i, local_path) != 0) {
            free(local_path);
            goto cleanup;
        }
        free(local_path);
    }

    printf("Downloaded and extracted %s (%s)\n", mod.id, mod.name ? mod.name : "unknown");
    result = 0;

cleanup:
    if (result != 0) {
        fprintf(stderr, "Download failed.\n");
    }
    free(downloaded_at);
    mod_metadata_free(&mod);
    free(mods_dir);
    free(mod_dir);
    free(archive_path);
    free(extracted_path);
    free(screenshots_dir);
    db_close();
    return result;
}

static int configure_levelset(const char *ini_path, const char *levelset_path) {
    IniDoc *doc = spm_ini_load(ini_path);
    int result = -1;
    if (!doc) {
        return -1;
    }
    spm_ini_set(doc, "levelset", "levelset_name", levelset_path ? levelset_path : "");
    result = spm_ini_save(doc, ini_path);
    spm_ini_free(doc);
    return result;
}

static int launch_sdlpop_process(const char *exe_path) {
    pid_t pid;
    int status = 0;
    char *exe_dir = util_parent_dir(exe_path);
    if (!exe_dir) {
        return -1;
    }

    pid = fork();
    if (pid < 0) {
        free(exe_dir);
        return -1;
    }

    if (pid == 0) {
        chdir(exe_dir);
        execl(exe_path, exe_path, (char *)NULL);
        _exit(127);
    }

    free(exe_dir);
    if (waitpid(pid, &status, 0) < 0) {
        return -1;
    }

    if (WIFEXITED(status)) {
        return WEXITSTATUS(status);
    }
    return -1;
}

static int app_refresh_catalog(void *userdata) {
    AppContext *app = (AppContext *)userdata;
    db_close();
    if (do_sync(app->data_dir) != 0) {
        return -1;
    }
    return reopen_database(app->data_dir);
}

static int app_download_mod(const char *mod_id, void *userdata) {
    AppContext *app = (AppContext *)userdata;
    db_close();
    if (do_download(app->data_dir, mod_id) != 0) {
        return -1;
    }
    return reopen_database(app->data_dir);
}

static int run_browser(const AppContext *app) {
    SDL_Window *window = NULL;
    SDL_Renderer *renderer = NULL;
    UICallbacks callbacks;
    char *selected_mod = NULL;
    int result = 0;

    if (reopen_database(app->data_dir) != 0) {
        fprintf(stderr, "Failed to open local database.\n");
        return 1;
    }
    if (db_get_mod_count() == 0) {
        db_close();
        if (do_sync(app->data_dir) != 0 || reopen_database(app->data_dir) != 0) {
            db_close();
            return 1;
        }
    }

    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER) != 0) {
        fprintf(stderr, "SDL init failed: %s\n", SDL_GetError());
        db_close();
        return 1;
    }

    window = SDL_CreateWindow("SDLPopMod", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, 1280, 720,
                              SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
    renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!renderer && window) {
        renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_SOFTWARE);
    }
    if (!window || !renderer) {
        fprintf(stderr, "SDL window creation failed: %s\n", SDL_GetError());
        result = 1;
        goto cleanup;
    }

    callbacks.refresh_catalog = app_refresh_catalog;
    callbacks.download_mod = app_download_mod;
    callbacks.data_dir = app->data_dir;
    callbacks.userdata = (void *)app;
    if (ui_init(window, renderer, &callbacks) != 0) {
        fprintf(stderr, "UI initialization failed.\n");
        result = 1;
        goto cleanup;
    }

    while ((selected_mod = (char *)ui_run_browser(window, renderer)) != NULL) {
        ModMetadata mod;
        char *extract_dir = NULL;
        char *mods_dir = NULL;
        char *mod_dir = NULL;
        char *played_at = NULL;
        memset(&mod, 0, sizeof(mod));

        if (!app->sdlpop_exe || !app->ini_path) {
            fprintf(stderr, "Play requested, but --sdlpop-exe and --ini are required.\n");
            free(selected_mod);
            selected_mod = NULL;
            continue;
        }

        if (db_get_mod(selected_mod, &mod) != 0) {
            fprintf(stderr, "Could not load selected mod metadata.\n");
            free(selected_mod);
            selected_mod = NULL;
            continue;
        }

        if (saves_init(app->data_dir, app->ini_path) == 0) {
            saves_swap_in(selected_mod);
        }
        mods_dir = util_path_join(app->data_dir, "mods");
        mod_dir = util_path_join(mods_dir, selected_mod);
        extract_dir = util_path_join(mod_dir, "extracted");
        if (!extract_dir || configure_levelset(app->ini_path, extract_dir) != 0) {
            fprintf(stderr, "Failed to configure SDLPoP.ini for mod %s\n", selected_mod);
            free(mods_dir);
            free(mod_dir);
            free(extract_dir);
            mod_metadata_free(&mod);
            free(selected_mod);
            selected_mod = NULL;
            continue;
        }

        if (launch_sdlpop_process(app->sdlpop_exe) != 0) {
            fprintf(stderr, "Launching SDLPoP failed for %s\n", app->sdlpop_exe);
        }

        if (saves_init(app->data_dir, app->ini_path) == 0) {
            saves_swap_out(selected_mod);
        }
        configure_levelset(app->ini_path, "");
        played_at = util_iso8601_now();
        db_record_mod_played(selected_mod, played_at);
        db_set_setting("active_mod_id", selected_mod);
        free(played_at);
        free(mods_dir);
        free(mod_dir);
        free(extract_dir);
        mod_metadata_free(&mod);
        free(selected_mod);
        selected_mod = NULL;
    }

cleanup:
    ui_shutdown();
    if (renderer) {
        SDL_DestroyRenderer(renderer);
    }
    if (window) {
        SDL_DestroyWindow(window);
    }
    SDL_Quit();
    db_close();
    return result;
}

int main(int argc, char **argv) {
    const char *data_dir_override = NULL;
    const char *download_id = NULL;
    const char *sdlpop_exe = NULL;
    const char *ini_path = NULL;
    char *owned_ini_path = NULL;
    int sync = 0;
    int browser = 0;
    int i;
    char *data_dir;
    int result;
    AppContext app;

    for (i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--data-dir") == 0) {
            if (i + 1 >= argc) {
                print_usage(stderr);
                return 1;
            }
            data_dir_override = argv[++i];
        } else if (strcmp(argv[i], "--sdlpop-exe") == 0) {
            if (i + 1 >= argc) {
                print_usage(stderr);
                return 1;
            }
            sdlpop_exe = argv[++i];
        } else if (strcmp(argv[i], "--ini") == 0) {
            if (i + 1 >= argc) {
                print_usage(stderr);
                return 1;
            }
            ini_path = argv[++i];
        } else if (strcmp(argv[i], "--sync") == 0) {
            sync = 1;
        } else if (strcmp(argv[i], "--browser") == 0) {
            browser = 1;
        } else if (strcmp(argv[i], "--download") == 0) {
            if (i + 1 >= argc) {
                print_usage(stderr);
                return 1;
            }
            download_id = argv[++i];
        } else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            print_usage(stdout);
            return 0;
        } else {
            print_usage(stderr);
            return 1;
        }
    }

    if ((sync ? 1 : 0) + (download_id ? 1 : 0) + (browser ? 1 : 0) > 1) {
        print_usage(stderr);
        return 1;
    }

    data_dir = util_resolve_data_dir(data_dir_override);
    if (!data_dir) {
        fprintf(stderr, "Unable to resolve data directory.\n");
        return 1;
    }

    if (!sync && !download_id && !browser) {
        browser = 1;
    }

    if (!sdlpop_exe) {
        sdlpop_exe = getenv("SDLPOPMOD_SDLPOP_EXE");
    }
    if (!ini_path) {
        ini_path = getenv("SDLPOPMOD_SDLPOP_INI");
    }
    if (!ini_path && sdlpop_exe) {
        char *exe_dir = util_parent_dir(sdlpop_exe);
        owned_ini_path = exe_dir ? util_path_join(exe_dir, "SDLPoP.ini") : NULL;
        free(exe_dir);
        if (owned_ini_path) {
            ini_path = owned_ini_path;
        }
    }

    app.data_dir = data_dir;
    app.sdlpop_exe = sdlpop_exe;
    app.ini_path = ini_path;

    if (sync) {
        result = do_sync(data_dir);
    } else if (download_id) {
        result = do_download(data_dir, download_id);
    } else {
        result = run_browser(&app);
    }
    free(owned_ini_path);
    free(data_dir);
    return result;
}
