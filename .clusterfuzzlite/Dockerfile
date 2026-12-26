# Pinned by digest so a build uses exactly the image that was reviewed; Dependabot
# (.github/dependabot.yml) proposes the new digest when the image moves.
FROM gcr.io/oss-fuzz-base/base-builder@sha256:2c4bb830ab74f9ade2249dbd79755d9fe9558f3f8c384b61b78bfc3f63561349
RUN apt-get update && apt-get install -y --no-install-recommends liblz4-dev zip
COPY . $SRC/abm-io
WORKDIR $SRC/abm-io
COPY .clusterfuzzlite/build.sh $SRC/
