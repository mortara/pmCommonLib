#include "security.hpp"
#include "../pmCommonLib.hpp"

String pmSecurityClass::CheckCredentials(const String &user, const String &password)
{
    if(user.length() == 0)
        return "The user name must not be empty.";

    if(user.indexOf(':') >= 0)
        return "The user name must not contain a colon.";

    if(password.length() == 0)
        return "";

    if(password.length() < PMSECURITY_MIN_PASSWORD_LENGTH)
        return "The password needs at least " + String(PMSECURITY_MIN_PASSWORD_LENGTH) + " characters.";

    if(password.length() > PMSECURITY_MAX_PASSWORD_LENGTH)
        return "The password can have " + String(PMSECURITY_MAX_PASSWORD_LENGTH) + " characters at most.";

    for(size_t i = 0; i < password.length(); i++)
    {
        // WPA2 passphrases are limited to printable ASCII.
        if(password[i] < 32 || password[i] > 126)
            return "The password may only contain letters, digits and common punctuation.";
    }

    return "";
}

void pmSecurityClass::Setup()
{
    JsonDocument doc = pmCommonLib.ConfigHandler.LoadConfigFile(SecurityConfigFilePath);

    {
        pmLockGuard guard(_lock);

        #ifdef PMCOMMON_DEFAULT_PASSWORD
        // SetDefaultCredentials() may already have been called.
        if(_password.length() == 0)
        {
            if(CheckCredentials(_user, PMCOMMON_DEFAULT_PASSWORD) == "")
                _password = PMCOMMON_DEFAULT_PASSWORD;
            else
                Serial.println("PMCOMMON_DEFAULT_PASSWORD is not usable as password, ignoring it");
        }
        #endif

        if(doc["User"].is<String>())
        {
            _user = doc["User"].as<String>();
            _password = doc["Pass"].as<String>();
            _stored = true;
        }

        apply();
    }

    if(!Enabled())
        pmLogging.LogLn("WARNING: no password set, web interface, OTA and setup access point are open to everyone");
}

void pmSecurityClass::Begin()
{
    ConfigHTTPRegisterFunction f1 = std::bind(&pmSecurityClass::page, this, std::placeholders::_1);
    ConfigHTTPRegisterFunction f2 = std::bind(&pmSecurityClass::pagePOST, this, std::placeholders::_1);
    pmCommonLib.ConfigHandler.RegisterConfigPage("security", f1, f2, "Security");

    // Server wide, so it also covers WebSerial and every page the
    // application registers.
    AsyncWebServer *server = pmCommonLib.WebServer.GetServer();
    if(server != nullptr && !_attached)
    {
        server->addMiddleware(&_auth);
        _attached = true;
    }
}

void pmSecurityClass::apply()
{
    // Called with _lock held.
    _enabled = _password.length() > 0;

    _auth.setRealm("pmCommonLib");
    _auth.setAuthFailureMessage("Authentication required");
    _auth.setUsername(_user.c_str());
    _auth.setPassword(_password.c_str());

    // Without credentials the middleware lets every request pass.
    _auth.setAuthType(AsyncAuthType::AUTH_DIGEST);
    _auth.generateHash();

    _revision++;
}

bool pmSecurityClass::save()
{
    JsonDocument data;
    data["User"] = _user;
    data["Pass"] = _password;
    return pmCommonLib.ConfigHandler.SaveConfigFile(SecurityConfigFilePath, data);
}

bool pmSecurityClass::SetDefaultCredentials(const String &user, const String &password)
{
    if(CheckCredentials(user, password) != "")
    {
        pmLogging.LogLn("Default credentials rejected: " + CheckCredentials(user, password));
        return false;
    }

    pmLockGuard guard(_lock);

    // What was saved on the config page stays in charge.
    if(_stored)
        return true;

    _user = user;
    _password = password;
    apply();

    return true;
}

bool pmSecurityClass::SetCredentials(const String &user, const String &password)
{
    if(CheckCredentials(user, password) != "")
        return false;

    {
        pmLockGuard guard(_lock);

        _user = user;
        _password = password;
        _stored = true;

        apply();
        save();
    }

    pmLogging.LogLn(Enabled() ? "Password protection enabled" : "WARNING: password protection disabled");

    return true;
}

String pmSecurityClass::page(AsyncWebServerRequest *request)
{
    String html;

    if(Enabled())
        html += pmConfigHandler::Notice("Password protection is active for the web interface, OTA updates and the setup access point.");
    else
        html += pmConfigHandler::Notice("No password set. Web interface, WebSerial, OTA updates and the setup access point are open to everyone in reach.", true);

    html += pmConfigHandler::FormStart("security");
    html += pmConfigHandler::TextField("user", "User name", _user);
    html += pmConfigHandler::TextField("pass", "New password", "", "password",
                                       String(PMSECURITY_MIN_PASSWORD_LENGTH) + " to " + String(PMSECURITY_MAX_PASSWORD_LENGTH) + " characters. Leave empty to keep the current password.");
    html += pmConfigHandler::TextField("pass2", "Repeat new password", "", "password");
    html += pmConfigHandler::FormEnd();

    if(Enabled())
    {
        html += "<form action='/config/security.html' method='POST' onsubmit=\"return confirm('Remove the password protection?')\">"
                "<input type='hidden' name='action' value='remove'>"
                "<div class='form-actions'><input class='btn-danger' type='submit' value='Remove password'></div></form>";
    }

    html += "<p class='muted'>The password is sent to the device in plain text when it is changed, and it is stored unencrypted on the device. "
            "Set it from a network you trust. The OTA password follows a change immediately; removing it takes effect after a restart.</p>";

    return html;
}

String pmSecurityClass::pagePOST(AsyncWebServerRequest *request)
{
    if(request->hasParam("action", true) && request->getParam("action", true)->value() == "remove")
    {
        SetCredentials(_user, "");
        return page(request);
    }

    String user = request->hasParam("user", true) ? request->getParam("user", true)->value() : _user;
    String pass = request->hasParam("pass", true) ? request->getParam("pass", true)->value() : String("");
    String pass2 = request->hasParam("pass2", true) ? request->getParam("pass2", true)->value() : String("");

    user.trim();

    if(pass != pass2)
        return pmConfigHandler::Notice("The two passwords do not match.", true) + page(request);

    // An empty field keeps the password, it does not remove it.
    if(pass == "")
        pass = _password;

    String problem = CheckCredentials(user, pass);
    if(problem != "")
        return pmConfigHandler::Notice(problem, true) + page(request);

    if(user == _user && pass == _password)
        return page(request);

    SetCredentials(user, pass);

    return pmConfigHandler::Notice("Saved. Your browser will ask for the new login on the next page.") + page(request);
}
