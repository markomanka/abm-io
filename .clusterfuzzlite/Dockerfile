# Pinned by digest so a build uses exactly the image that was reviewed; Dependabot
# (.github/dependabot.yml) proposes the new digest when the image moves.
FROM gcr.io/oss-fuzz-base/base-builder@sha256:2e30be41ad03cb314da9e391c1e3ffac654ea7f340835710d2fdf9cff699139a
RUN apt-get update && apt-get install -y --no-install-recommends liblz4-dev zip
COPY . $SRC/abm-io
WORKDIR $SRC/abm-io
COPY .clusterfuzzlite/build.sh $SRC/
