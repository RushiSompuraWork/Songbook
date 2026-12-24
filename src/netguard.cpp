#include "netguard.h"
#include "stationcheck.h"

#include <QHostInfo>

void NetGuard::whenPublic(const QUrl &url, QObject *context, std::function<void(bool)> done) {
    QHostAddress literal;
    if (url.host().isEmpty())
        return done(false);
    if (literal.setAddress(url.host()))
        return done(StationCheck::isPublic(literal));
    QHostInfo::lookupHost(url.host(), context, [done = std::move(done)](const QHostInfo &info) {
        bool ok = info.error() == QHostInfo::NoError && !info.addresses().isEmpty();
        for (const QHostAddress &a : info.addresses())
            ok = ok && StationCheck::isPublic(a);
        done(ok);
    });
}
