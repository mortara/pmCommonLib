#include <Arduino.h>
#include <atomic>
#include "ESPAsyncWebServer.h"
#include "../util/lock.hpp"

#ifndef PMSECURITY_H
#define PMSECURITY_H

#define SecurityConfigFilePath "/security_config.txt"

// WPA2 needs at least 8 characters and allows 63 at most. The same password
// protects the setup access point, so these limits apply to it as a whole.
#define PMSECURITY_MIN_PASSWORD_LENGTH 8
#define PMSECURITY_MAX_PASSWORD_LENGTH 63

// One password for everything a device offers over the network:
//  - the web interface including WebSerial (HTTP digest authentication)
//  - OTA updates
//  - the access point of the WiFi setup portal (WPA2)
//
// Without a password all of this is open, as it always was. A password can be
// set on the "Security" config page, or by the firmware with
// SetDefaultCredentials() or the build flag PMCOMMON_DEFAULT_PASSWORD. A
// password saved on the config page wins over the firmware default.
class pmSecurityClass
{
    private:
        // Guards _user and _password: the web server task changes them while
        // other tasks read them.
        mutable pmMutex _lock;
        String _user = "admin";
        String _password;
        bool _stored = false;
        bool _attached = false;
        std::atomic<bool> _enabled{false};
        std::atomic<uint32_t> _revision{0};

        AsyncAuthenticationMiddleware _auth;

        void apply();
        bool save();

        String page(AsyncWebServerRequest *request);
        String pagePOST(AsyncWebServerRequest *request);

    public:
        void Setup();
        void Begin();

        // Password used as long as none was saved on the config page. Call it
        // before pmCommonLib.Setup(), then even the access point of the very
        // first WiFi setup is protected.
        bool SetDefaultCredentials(const String &user, const String &password);

        // Sets and saves new credentials. An empty password removes the
        // protection. Returns false if the values are not acceptable.
        bool SetCredentials(const String &user, const String &password);

        // Empty if the values are fine, otherwise the reason why not.
        static String CheckCredentials(const String &user, const String &password);

        bool Enabled() const { return _enabled; }
        String User() const { pmLockGuard guard(_lock); return _user; }
        String Password() const { pmLockGuard guard(_lock); return _password; }

        // Counts up whenever the credentials change.
        uint32_t Revision() const { return _revision; }
};

#endif
