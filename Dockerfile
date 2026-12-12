# Podman image for this tree. ESP-IDF 6.1.1, the release the boards are flashed from.
# The repository is mounted at /work. This image does not copy the sources.
FROM espressif/idf:v6.1.1

COPY docker-build.sh /opt/esp/docker-build.sh
RUN chmod +x /opt/esp/docker-build.sh

WORKDIR /work
ENTRYPOINT ["/opt/esp/docker-build.sh"]
