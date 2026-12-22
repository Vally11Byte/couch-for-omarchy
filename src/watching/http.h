#pragma once

#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>

namespace WatchHttp {

using Response = std::function<void(int, QJsonObject)>;

inline void request(QNetworkAccessManager &network, QNetworkRequest request,
                    const QJsonObject &payload, Response done) {
    request.setTransferTimeout(5000);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::SameOriginRedirectPolicy);
    QNetworkReply *reply;
    if (payload.isEmpty()) {
        reply = network.get(request);
    } else {
        request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
        reply = network.post(request, QJsonDocument(payload).toJson(QJsonDocument::Compact));
    }
    QObject::connect(reply, &QNetworkReply::finished, reply, [reply, done = std::move(done)] {
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto object = QJsonDocument::fromJson(reply->readAll()).object();
        reply->deleteLater();
        done(status, object);
    });
}

}
